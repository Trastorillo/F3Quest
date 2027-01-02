#include "world/friend_visit.h"

#include <algorithm>
#include <cmath>

#include "net/seal.h"
#include "world/game_world.h"
#include "world/help_signal.h"

namespace f3 {
using f3net::Fight;
using f3net::Link;

namespace { constexpr int kHealth = 16, kRads = 54; }  // av::Health, av::RadiationRads

void FriendVisit::stop() {
    link_.close();
    items_.closed(link_);
    items_.start(FriendItems::kNobody, nullptr);
    actorsAt_ = 0, fellAt_ = -1, guestFell_ = guestDown_ = mayHelp_ = raised_ = making_ = false;
    alias_.clear();
    role_ = kOff;
    follow_ = {}, last_ = {};
    for (int i = 0; i < kOthers; ++i) other_[i] = {}, otherSeen_[i] = false;
    world_.clear();
    member_ = picked_ = 0, asked_ = again_ = false, campaign_ = {}, heroIn_ = {}, news_.clear();
    heard_ = seen_ = met_ = back_ = told_ = false;
    since_ = stuck_ = backAt_ = -1;
}

void FriendVisit::close() {
    stop();
    home_.clear();
}

void FriendVisit::openDoor(const std::string& myName) {
    if (role_ != kOff) return;
    stop();
    myName_ = myName;
    Link::Config c;
    c.role = f3net::Role::kHost, c.version = version_, c.name = myName, c.data = data_;
    c.port = 0, c.broadcast = false;  // el puerto lo dice la baliza
    link_.log = log;
    std::string err;
    if (!link_.open(c, &err)) {
        if (log) log("puerta para el amigo: " + err);
        return;
    }
    role_ = kHost;
    loads_ = 0;
}

void FriendVisit::closeDoor() {
    if (role_ == kHost) stop();
}

void FriendVisit::travel(const std::string& friendName, const f3net::Address& door, const std::string& myName, bool own, bool look, bool party) {
    if (role_ == kCalling || role_ == kThere) return;
    stop();
    friend_ = friendName, own_ = (own || look) && !party, look_ = look, party_ = party;
    Link::Config c;
    c.role = f3net::Role::kGuest, c.version = version_, c.name = myName, c.data = data_;
    c.port = 0, c.broadcast = false, c.address = door.text(true);
    link_.log = log;
    std::string err;
    if (!door.port || !link_.open(c, &err)) return say(News::kNoAnswer);
    link_.askWorld();
    role_ = kCalling;
}

void FriendVisit::host(double now, GameWorld* w) {
    // Ha cargado otra partida: el mundo del invitado ya no es este
    const uint32_t loads = w ? w->loads() : 0;
    const bool other = loads_ && loads != loads_;
    if (loads) loads_ = loads;
    if (other && party_ && link_.friendId() && link_.silence(now) <= kLost) {  // la campaña sigue, desde donde se guardó esa
        items_.closed(link_), items_.start(FriendItems::kNobody, nullptr);
        link_.newWorld();
        link_.post(f3net::packParty({f3net::Party::What::kReload}));
        heroIn_ = {}, again_ = true, guestDown_ = false;
        return;
    }
    if (!link_.friendId() || other || link_.silence(now) > kLost) {
        const bool was = met_;
        const bool fell = guestFell_;
        guestFell_ = false;
        const bool lost = !other && (link_.friendId() || now - cutAt_ < 3);
        if (link_.friendId()) {  // se le despide y la puerta queda abierta para otro
            const std::string me = myName_;
            const std::string who = friend_;
            stop();
            openDoor(me);
            friend_ = who;
            loads_ = loads;
        }
        met_ = seen_ = guestDown_ = false, last_ = {};
        if (was && party_ && w) w->autosaveSoon();  // cómo ha quedado su personaje
        if (was) say(fell ? News::kGuestFell : lost ? News::kGuestLost : News::kGuestLeft);
        return;
    }
    if (!met_) alias_.clear();
    friend_ = alias_.empty() ? link_.friendName() : alias_;
    // Desde que se le da el mundo, se le cuenta lo que cambie en el suelo
    if (link_.worldAsked() && w && w->canLend()) {
        link_.giveWorld(w->worldFor(party_ ? [this](const Campaign::Member& m) { return m.id == member_ || !mayPick || mayPick(m); } : std::function<bool(const Campaign::Member&)>(), party_ && owner ? owner() : ""));
        w->friendDrinks(seat_, false), items_.start(FriendItems::kHost, w);
        again_ = false;
    }
    if (heard_ && w && !again_ && items_.side() == FriendItems::kNobody) items_.start(FriendItems::kHost, w);  // ha vuelto de un corte
    if (heard_ && !met_) met_ = true, say(News::kGuestHere);  // sus posturas solo llegan cuando ya está en esta partida
}

// Lo de la campaña que llega
void FriendVisit::mail(double now, GameWorld* w) {
    using W = f3net::Party::What;
    for (f3net::Party& p : link_.takeParty()) {
        if (!party_) continue;
        if (role_ == kHost && w && !w->visiting()) {
            if (p.what == W::kPick) {
                const Campaign::Member* m = w->campaign.find(p.a);
                const bool yes = !m || p.a == member_ || !mayPick || mayPick(*m);
                if (yes) member_ = p.a;
                link_.post(f3net::packParty({W::kPicked, p.a, uint32_t(yes)}));
            } else if (p.what == W::kHero) {
                if (!member_ || p.a != member_ || again_ || !heroIn_.add(p, f3net::kMaxHero)) continue;
                if (w->keepMember(member_, owner ? owner() : "", heroIn_.bytes)) if (log) log("campaña: guardado " + GameWorld::onlineName(heroIn_.bytes));
                heroIn_ = {};
            } else if (p.what == W::kDown) {
                if (!met_ || again_ || p.b || guestDown_ == (p.a == 1)) continue;
                guestDown_ = p.a == 1;
                if (guestDown_) link_.post(f3net::packParty({W::kDown, 1}));
                if (guestFalls) guestFalls(guestDown_);
            } else if (p.what == W::kRaise) {
                if (met_ && !again_ && !guestDown_ && wantsRaise) wantsRaise(int(p.a) - 1);
            } else if (met_ && !again_) {
                if (all_) all_->asking = &items_, w->guestSeat(seat_);
                w->partyAsks(seat_, friend_, p);
                if (all_) all_->asking = nullptr;
            }
        } else if (role_ == kCalling || role_ == kThere) {
            if (p.what == W::kPicked) {
                if (p.a != picked_) continue;
                picked_ = 0;
                if (p.b) member_ = p.a;
                else asked_ = false, campaign_.all.erase(std::remove_if(campaign_.all.begin(), campaign_.all.end(), [&](const auto& m) { return m.id == p.a; }), campaign_.all.end()), say(News::kTaken);
            } else if (p.what == W::kReload) {
                if (role_ != kThere) continue;
                items_.start(FriendItems::kNobody, nullptr);
                role_ = kCalling, again_ = true, world_.clear(), news_.clear(), since_ = now, stuck_ = -1, fellAt_ = -1, mayHelp_ = raised_ = told_ = false;
                link_.askWorld();
                say(News::kAgain);
            } else if (p.what == W::kDown || p.what == W::kRaise) {
                if (role_ != kThere) continue;
                if (p.what == W::kRaise) raised_ |= fellAt_ >= 0;
                else if (!p.b) mayHelp_ |= fellAt_ >= 0 && p.a == 1;
                else if (otherFalls) otherFalls(int(p.b) - 1, p.a == 1);
            } else if (news_.size() < 4096) news_.push_back(std::move(p));
        }
    }
    if (role_ != kThere || !w || !w->visiting()) return;
    for (const f3net::Party& p : std::exchange(news_, {})) w->partyNews(p);
}

void FriendVisit::raise() {
    if (guestDown()) link_.post(f3net::packParty({f3net::Party::What::kRaise, 1}));
}

void FriendVisit::askRaise(int other) {
    if (party_ && role_ == kThere) link_.post(f3net::packParty({f3net::Party::What::kRaise, uint32_t(1 + other)}));
}

void FriendVisit::tellDown(int other, bool down) {
    if (party_ && guestHere()) link_.post(f3net::packParty({f3net::Party::What::kDown, down ? 1u : 2u, uint32_t(1 + other)}));
}

// En pie otra vez, con media salud
void FriendVisit::standUp(GameWorld& w) {
    ActorHooks& a = w.actorHooks();
    a.restoreAV(kHookPlayerRef, kHealth, std::max(1.0, a.getPermanentAV(kHookPlayerRef, kHealth) / 2 - a.getAV(kHookPlayerRef, kHealth)));
    if (const double rads = a.getAV(kHookPlayerRef, kRads); rads > 800) a.restoreAV(kHookPlayerRef, kRads, rads - 800);
    w.combatHooks().visitorUp();
    fellAt_ = -1, mayHelp_ = raised_ = false;
    link_.post(f3net::packParty({f3net::Party::What::kDown, 2}));
}

// Con qué personaje de la campaña se entra: se pregunta en la partida propia, antes de irse
bool FriendVisit::choose(double now, GameWorld& w) {
    if (member_) return true;
    if (picked_) {
        if (now - pickedAt_ > kNoAnswer) stop(), say(News::kNoAnswer);
        return false;
    }
    if (asked_ || w.menuOpen() || w.hookMenuOpen()) return false;
    std::vector<std::string> names;
    for (const Campaign::Member& m : campaign_.all) names.push_back(help_text::own(m.name, m.level));
    names.push_back(help_text::kNewHero), names.push_back(help_text::kCancel);
    asked_ = w.ask(help_text::whichHero(friend_), names, [this](int i) {
        if (role_ != kCalling || member_ || picked_) return;
        const size_t n = campaign_.all.size();
        if (i < 0 || size_t(i) > n) return stop(), say(News::kNobody);
        uint32_t id = size_t(i) < n ? campaign_.all[size_t(i)].id : 0;
        while (!id) f3net::randomBytes(reinterpret_cast<uint8_t*>(&id), sizeof id);
        picked_ = id, pickedAt_ = -1;
        link_.post(f3net::packParty({f3net::Party::What::kPick, id}));
    });
    return false;
}

void FriendVisit::call(double now, GameWorld* w, bool ready) {
    auto give = [&](News n, const std::string& why = "") {
        if (again_ && w) return home(*w, n);  // ya estaba en la otra partida
        stop();
        say(n, why);
    };
    if (world_.empty()) {
        const Link::State s = link_.state();
        if (s == Link::State::kVersion) return give(News::kVersion);
        if (s == Link::State::kData) return give(News::kData);
        if (s == Link::State::kBusy) return give(News::kBusy);
        if (now - since_ > (link_.friendId() ? kPatience : kNoAnswer) || link_.silence(now) > kNoAnswer) return give(News::kNoAnswer);
        if (link_.toldToWait() && !told_) told_ = true, say(News::kWait);
        if (!link_.takeWorld(world_)) return;
        stuck_ = now;
        if (party_) campaign_ = readCampaign(world_);
        if (party_ && !campaign_.id) return give(News::kFailed);
    }
    if (again_) {  // ya se estaba allí: el mismo personaje, como está en la partida que ha cargado el anfitrión
        if (!w) return;
    } else if (party_ && w && ready) {
        if (!link_.friendId() || link_.silence(now) > kLost) return give(News::kNoAnswer);
        if (now - stuck_ > kChoosing) return give(News::kNobody);
        if (picked_ && pickedAt_ < 0) pickedAt_ = now;
        if (!choose(now, *w)) return;
    }
    if (!again_ && (!w || !ready || w->menuOpen() || w->hookMenuOpen())) {  // con un menú delante, al cerrarlo
        if (now - stuck_ > (party_ ? kChoosing : kPatience) || !link_.friendId()) give(News::kNoAnswer);
        return;
    }
    std::string why;
    if (!again_ && !w->canVisit(&why, party_)) return give(News::kBadMoment, why);
    if (!again_ && !w->canSave()) {  // un guion a medias: enseguida acaba
        if (now - stuck_ > kPatience) give(News::kFailed);
        return;
    }
    if (!again_) {
        home_ = w->saveGame();
        if (keep) keep(home_);
    }
    std::string err;
    std::vector<uint8_t> who;
    if (party_) {
        const Campaign::Member* m = campaign_.find(member_);
        who = m ? m->hero : again_ ? keptHero_ : who;
    } else who = own_ ? w->onlineGame() : hero ? hero() : who;
    making_ = !own_ && GameWorld::onlineName(who).empty();
    keptHero_ = own_ ? home_ : who, campaign_ = {};
    if (making_) who = w->newcomerGame();
    const bool ok = w->visitGame(home_, who, world_, &err);
    world_.clear();
    if (loaded) loaded();
    if (!ok) {
        if (log) log("no se entra en la partida del amigo: " + err);
        home_.clear(), again_ = false;
        return give(News::kFailed);
    }
    role_ = kThere;
    w->together = party_;
    follow_ = {}, farAt_ = -100;
    fresh_ = true, boardAt_ = -1;
    loads_ = w->loads();
    stuck_ = -1;
    health_ = w->actorHooks().getAV(kHookPlayerRef, kHealth);
    if (making_) w->makeHero();
    items_.start(FriendItems::kGuest, w);
    if (!std::exchange(again_, false)) say(News::kArrived);
}

// El personaje como está: en su partida, o en su sitio el del online. A medio hacer no se guarda: la próxima vez se empieza otra vez
void FriendVisit::saveHero(GameWorld& w) {
    const auto& save = own_ ? keep : keepHero;
    if ((party_ ? !link_.friendId() : !save) || making_ || look_ || !w.visiting()) return;
    std::vector<uint8_t> now = own_ ? w.carryHome(home_) : w.onlineGame();
    if (now == keptHero_) return;
    if (party_) for (const f3net::Party& p : f3net::cut(f3net::Party::What::kHero, member_, now)) link_.post(f3net::packParty(p));
    else save(now);
    keptHero_ = std::move(now);
}

void FriendVisit::home(GameWorld& w, News why) {
    // Si ha caído, vuelve vivo y con la salud que tenía al llegar
    if (fellAt_ >= 0 || w.combatHooks().visitorFell()) {
        if (!party_) why = News::kFell;  // en una campaña no se vuelve por eso
        const double now = w.actorHooks().getAV(kHookPlayerRef, kHealth);
        if (now < health_) w.actorHooks().restoreAV(kHookPlayerRef, kHealth, health_ - now);
    }
    const bool made = !making_;
    stop();
    items_.settle(w);
    making_ = !made;
    saveHero(w);
    making_ = false;
    std::string err;
    bool back = false;
    if (own_ && !look_) back = w.loadGame(w.carryHome(home_), &err);
    if (own_ && !look_ && !back && log) log("no se vuelve con lo que llevaba: " + err);
    if (!back && !w.loadGame(home_, &err) && log) log("no se vuelve a la partida propia: " + err);
    home_.clear();
    if (loaded) loaded();
    say(why);
}

void FriendVisit::there(double now, GameWorld* w, bool ready) {
    if (!w) return;
    if (w->loads() != loads_) {  // ha cargado otra partida: ya no está aquí
        close();
        return;
    }
    if (back_) {  // lo último que ha dejado allí, antes de irse
        if (backAt_ < 0) {
            backAt_ = now;
            if (party_ && w->combatHooks().visitorFell()) standUp(*w);
            if (party_) return saveHero(*w);  // y cómo queda su personaje
        }
        if (link_.allHeard() || link_.silence(now) > 1 || now - backAt_ > 2) return home(*w, News::kBack);
    }
    if (party_ && w->combatHooks().visitorFell()) {  // en la campaña no se va: lo levanta un amigo donde esté, o al rato, al lado del anfitrión
        if (!link_.friendId()) return home(*w, News::kEnded);
        if (link_.silence(now) > kLost) return home(*w, News::kLostHost);
        if (fellAt_ < 0) {
            fellAt_ = now, mayHelp_ = raised_ = false;
            link_.post(f3net::packParty({f3net::Party::What::kDown, 1}));
            say(News::kDowned);
        }
        if (!raised_ && now - fellAt_ <= (mayHelp_ ? kDownHelp : kDown)) return;
        const bool helped = raised_;
        standUp(*w);
        if (helped) return say(News::kRaised);
        follow_ = {};
        if (heard_ && ready) {
            const float to[3] = {pose_.eye[0], pose_.eye[1], pose_.feetZ};
            w->visitMove(pose_.place, to, pose_.headYaw);
        }
        return;
    }
    if (w->combatHooks().visitorFell() && fellAt_ < 0) {
        fellAt_ = now;
        Fight e;
        e.type = Fight::Fell, e.place = 1;  // el sitio da igual
        link_.post(f3net::packFight(e));
    }
    if (fellAt_ >= 0 && now - fellAt_ > kFallen && (link_.allHeard() || now - fellAt_ > 2 * kFallen + 1)) return home(*w, News::kFell);
    if (look_ && fellAt_ < 0)  // ni el agua, ni la radiación, ni una caída
        if (const double at = w->actorHooks().getAV(kHookPlayerRef, kHealth); at < health_) w->actorHooks().restoreAV(kHookPlayerRef, kHealth, health_ - at);
    if (!link_.friendId()) return home(*w, News::kEnded);
    if (link_.silence(now) > kLost) return home(*w, News::kLostHost);
    // En cuanto cambia lo que lleva, y a ratos por lo demás: experiencia, habilidades, ventajas
    if (fellAt_ < 0 && ((now - keptAt_ > 2 && items_.takeChanged()) || now - keptAt_ > (party_ ? 3 : 10))) {
        keptAt_ = now;
        saveHero(*w);
    }
    if (making_) {  // en los menús: se queda donde está hasta que acabe
        if (w->makingHero()) return;
        making_ = false, health_ = w->actorHooks().getAV(kHookPlayerRef, kHealth);
        saveHero(*w);
    }
    // Un sitio que no se llega a cargar
    if (ready) stuck_ = -1;
    else if (stuck_ < 0) stuck_ = now;
    else if (now - stuck_ > kPatience) return home(*w, News::kFailed);
    if (!heard_ || !ready) return;
    float at[3];
    const uint32_t place = w->playerSpace(at);
    const auto aboard = [&](bool landed = false) { return pose_.ride.on && (pose_.ride.flying || landed) && pose_.ride.seat != f3net::Ride::kNone && takeAboard && takeAboard(pose_); };
    if (boardAt_ >= 0 && (now - boardAt_ > kBoard || aboard(!look_))) boardAt_ = -1;
    // En el mismo mundo pero lejos: ha hecho un viaje rápido, o el invitado se aleja demasiado
    if (pose_.place == place && std::hypot(at[0] - pose_.eye[0], at[1] - pose_.eye[1]) > kLeash && now - farAt_ > 2) {
        farAt_ = now;
        if (aboard()) return;  // a su lado sería en el aire
        follow_ = {};
        const float to[3] = {pose_.eye[0], pose_.eye[1], pose_.feetZ};
        w->visitMove(place, to, pose_.headYaw);
        return;
    }
    switch (follow_.update(now, &pose_, link_.friendId(), place, false)) {
        case f3net::Follow::Do::kLoad: {
            const float to[3] = {pose_.eye[0], pose_.eye[1], pose_.feetZ};
            w->visitMove(pose_.place, to, pose_.headYaw);
            break;
        }
        case f3net::Follow::Do::kBeside:
            if (const bool fresh = std::exchange(fresh_, false); !aboard(fresh && !look_)) {
                if (beside) beside(pose_);
                if (fresh) boardAt_ = now;
            }
            break;
        default: break;
    }
}

void FriendVisit::update(double now, GameWorld* w, bool ready, const f3net::Pose* mine) {
    items_.log = log;
    if (w) w->trade = all_ ? static_cast<VisitTrade*>(all_) : &items_, items_.settle(*w);
    items_.onlyLook(look_);
    if (role_ == kOff) {
        if (w) w->combatHooks().resetVisitFight(seat_);
        return;
    }
    if (since_ < 0) since_ = now;
    // El invitado no enseña su postura hasta estar en la otra partida: en la suya, el sitio puede ser el mismo
    if (link_.silence(now) > f3net::PoseTrack::kLost) cutAt_ = now;
    link_.update(now, role_ == kCalling || !ready ? nullptr : mine);
    heard_ = link_.friendPose(now, pose_);
    if (heard_) last_ = pose_;
    mail(now, w);
    if (w && (role_ == kHost || role_ == kThere)) items_.update(*w, link_), items_.closed(link_);
    if (role_ == kHost) host(now, w);
    else if (role_ == kCalling) call(now, w, ready);
    else if (role_ == kThere) there(now, w, ready);
    float at[3];
    seen_ = heard_ && ready && w && together() && pose_.place && pose_.place == w->playerSpace(at);
    if (role_ == kHost && seen_ && !look_ && leads_) w->whaleTogether(whaleAt_ > 0 ? float(now - whaleAt_) : 0, std::hypot(at[0] - pose_.eye[0], at[1] - pose_.eye[1]), seat_);
    for (int i = 0; i < kOthers; ++i) {
        otherSeen_[i] = false;
        if (f3net::Pose o; role_ == kThere && link_.otherPose(now, o, i)) other_[i] = o, otherSeen_[i] = ready && w && o.place && o.place == w->playerSpace(at);
    }
    whaleAt_ = now;
    auto events = link_.takeFight();
    if (w) {
        const bool received = !events.empty();
        for (const Fight& e : events) guestFell_ |= role_ == kHost && e.type == Fight::Fell;
        if (!seat_) w->combatHooks().visitLook(look_);
        w->combatHooks().visitFight(seat_, seen_ && !back_ ? &pose_ : nullptr, role_ == kThere, w->menuOpen() || w->hookMenuOpen() || fallen(), events);
        if (role_ == kThere && (received || !events.empty())) items_.playerChanged();
        if (seen_) for (const auto& event : events) link_.post(f3net::packFight(event));
    }
    if (role_ == kThere) {
        const auto frame = link_.takeActors();
        if (sawActors && !frame.all.empty()) sawActors(frame);
        if (seen_ && w->visiting() && frame.place == pose_.place) w->combatHooks().applyActors(frame);
    } else if (role_ == kHost && seen_ && now >= actorsAt_) {
        actorsAt_ = now + 0.1;
        f3net::Actors frame;
        frame.place = pose_.place;
        w->combatHooks().collectActors(seat_, at, frame);
        link_.sendActors(frame);
    }
}

}  // namespace f3
