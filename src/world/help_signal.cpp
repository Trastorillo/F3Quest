#include "world/help_signal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#include "world/character.h"
#include "world/facegen.h"
#include "world/game_world.h"
#include "world/inventory.h"

namespace f3 {
using f3net::Beacons;

namespace {
void packFace(const ActorLook& a, f3net::Look& l) {
    l.race = a.race, l.hair = a.hair, l.eyes = a.eyes, l.female = a.female, l.hasHairColor = a.hasHairColor, l.hasFace = a.hasFace;
    std::copy(a.hairColor, a.hairColor + 3, l.hairColor);
    l.headParts = a.headParts;
    l.face.clear();
    static_assert(f3net::kFaceNumbers == kFaceGS + kFaceGA + kFaceTS);
    if (!a.hasFace) return;
    l.face.assign(a.face.gs, a.face.gs + kFaceGS);
    l.face.insert(l.face.end(), a.face.ga, a.face.ga + kFaceGA);
    l.face.insert(l.face.end(), a.face.ts, a.face.ts + kFaceTS);
}
}  // namespace

void HelpSignal::attach(CharacterSystem& cs) {
    cs.saves.beaconOn = [this] { return net_.raised(); };
    cs.saves.toggleBeacon = [this] { askGuests(false); };
    cs.saves.roomLeft = [this](int& left) -> std::string {
        left = net_.raised() ? freeSeats() : 0;
        if (!left) return {};
        return !relay_.hosting() ? "WI-FI" : !relay_.in() ? help_text::kConnecting : public_ ? help_text::kPublic : relay_.code();
    };
    cs.saves.searching = [this] { return net_.scanning(); };
    cs.saves.detectBeacons = [this] { detect(); };
    cs.saves.travelTo = [this](uint32_t id) { travelTo(id); };
    cs.saves.together = [this] { return together(); };
    cs.saves.goBack = [this] { goBack(); };
    cs.saves.shareMeta = [this] { shareMeta(); };
    cs.saves.metaShared = [this] {
        for (int i = 0; i < kFriends; ++i) if (at(i).together() && !seats_[i].metaSent) return false;
        return true;
    };
    cs.saves.friendMetas = [this] {
        std::vector<std::pair<std::string, std::string>> all;
        for (int i = 0; i < kFriends; ++i)
            if (!seats_[i].friendMeta.empty()) all.push_back({help_text::onMeta(friendName(i)), seats_[i].friendMeta});
        return all;
    };
    cs.saves.voice = [this](std::vector<std::pair<std::string, std::string>>& theirs) {
        for (int i = 0; i < kFriends; ++i)
            if (const std::string who = friendName(i); !who.empty())
                theirs.push_back({help_text::voiceOf(who), (i && visit_.away() ? others_[i - 1].voice : at(i).friendVoice()) == 1 ? "ON" : "OFF"});
        return voice_;
    };
    cs.saves.toggleVoice = [this] { toggleVoice(); };
    cs.saves.mic = [this]() -> std::string { return !micOn_ ? "OFF" : mic_ == Mic::kDenied ? "NOT ALLOWED" : mic_ == Mic::kFailed ? "NOT AVAILABLE" : "ON"; };
    cs.saves.toggleMic = [this] { toggleMic(); };
    cs_ = &cs;
    for (int i = 0; i < kFriends; ++i) {
        net_.via(&rooms_[i], i), at(i).via(&rooms_[i]);
        at(i).share(&trades_, i);
        at(i).mayPick = [this, i](const Campaign::Member& m) { return mayPick(i, m); };
        at(i).owner = [this, i] { return at(i).link().friendRelayed() ? room(i).friendWho() : std::string(); };
        at(i).heardFrom([this, i](f3net::Kind kind, const std::vector<uint8_t>& packet) {
            const FriendVisit& from = at(i);
            for (int j = 0; j < kFriends; ++j)
                if (j != i && from.guestHere() && (kind != f3net::Kind::kVoice || (from.friendVoice() == 1 && at(j).friendVoice() == 1)))
                    at(j).passOn(packet, among(i, j));
        });
    }
    if (relay_.available()) {
        cs.saves.friendCode = [this] { return !relay_.hosting() ? "" : relay_.in() ? relay_.code() : std::string(help_text::kConnecting); };
        cs.saves.enterCode = [this] { enterCode(); };
    }
    if (relay_.available() && list_.available()) {
        cs.saves.friendCode = [this] {
            return !relay_.hosting() ? "" : !relay_.in() ? std::string(help_text::kConnecting) : public_ ? std::string(help_text::kPublic) : relay_.code();
        };
        cs.saves.togglePublic = [this] { askGuests(true); };
        cs.saves.lookPublic = [this] { lookPublic(); };
        cs.saves.publicBeacons = [this](std::string& note) {
            using S = f3net::PublicList::State;
            std::vector<CharacterSystem::SaveMenu::PublicRow> rows;
            for (const f3net::PublicBeacon& b : list_.all()) rows.push_back({b.name, (saved(b.contact) ? "FRIEND  " : "") + help_text::level(b.level), (b.campaign ? std::string(help_text::kCampaign) + ". " : "") + b.place + (b.place.empty() ? "" : ". ") + help_text::seatsTaken(b.taken, b.size)});
            note = list_.state() == S::kLooking ? std::string(help_text::kSearching) + "..." : list_.state() == S::kFailed ? help_text::kPublicFailed : rows.empty() ? help_text::kPublicNone : "";
            return rows;
        };
        cs.saves.answerPublic = [this](int i) { answerPublic(size_t(i)); };
        // Al refrescar, A no debe pasar de responder una baliza a desbloquear a todos.
        cs.saves.blockedPlayers = [this] {
            return list_.state() == f3net::PublicList::State::kLooking ? 0 : int(blocked_.size());
        };
        cs.saves.unblockAll = [this] { unblockAll(); };
        cs.saves.stranger = [this](int i) { return isStranger(i) ? friendName(i) : std::string(); };
        cs.saves.mayTake = [this] { return std::none_of(visits_, visits_ + kFriends, [](FriendVisit& v) { return v.guestHere() && v.items().asksFirst(); }); };
        cs.saves.allowItems = [this](bool yes) { allowItems(yes); };
        cs.saves.friendAction = [this](int i) -> std::string {
            const auto& who = room(i).friendWho();
            if (file_.empty() || !at(i).together() || !at(i).link().friendRelayed() || who.empty() || !room(i).friendHere()) return {};
            return (saved(who) ? "REMOVE FRIEND " : "ADD FRIEND ") + friendName(i);
        };
        cs.saves.toggleFriend = [this](int i) {
            if (at(i).together() && at(i).link().friendRelayed() && room(i).friendHere())
                changeFriend(room(i).friendWho(), at(i).plainName());
        };
        cs.saves.contacts = [this] {
            std::vector<std::string> names;
            for (const auto& entry : contacts_) names.push_back(entry.second);
            return names;
        };
        cs.saves.contactMeta = [this](int i) -> std::string {
            if (i < 0 || size_t(i) >= contacts_.size()) return {};
            const auto at = metas_.find(std::next(contacts_.begin(), i)->first);
            return at == metas_.end() ? "" : at->second;
        };
        cs.saves.forgetContact = [this](int i) {
            if (i < 0 || size_t(i) >= contacts_.size()) return;
            const auto entry = *std::next(contacts_.begin(), i);
            changeFriend(entry.first, entry.second);
        };
        cs.saves.blockStranger = [this](int i) { block(i); };
    }
    if (relay_.available() && desk_.available()) {
        cs.saves.liveReport = [this] { return liveReport(); };
        cs.saves.toggleLiveReport = [this] { toggleLiveReport(); };
        cs.saves.debugVisit = [this] { return debugVisit(); };
    }
    for (int i = 0; i < kFriends; ++i) {
        at(i).tell = [this, i](FriendVisit::News n, const std::string& why) { news(i, n, why); };
        at(i).items().tell = [this](const std::string& s) { say(s); };
        at(i).guestFalls = [this, i](bool down) {
            say(down ? help_text::friendDown(friendName(i)) : help_text::friendUp(friendName(i)));
            for (int j = 0; j < kFriends; ++j) if (j != i) at(j).tellDown(among(i, j), down);
        };
        at(i).wantsRaise = [this, i](int other) { if (const int j = other < i ? other : other + 1; j < kFriends) at(j).raise(); };
        at(i).otherFalls = [this](int who, bool down) {
            if (who >= kOthers || !others_[who].here || std::exchange(others_[who].down, down) == down) return;
            say(down ? help_text::friendDown(others_[who].name) : help_text::friendUp(others_[who].name));
        };
        at(i).items().wants = [this, i] {
            if (now_ - seats_[i].wantedAt < 60) return;
            seats_[i].wantedAt = now_;
            say(help_text::wants(friendName(i)));
        };
        at(i).items().wantsLocker = [this, i] {
            if (now_ - lockerAt_[i] < 60) return;
            lockerAt_[i] = now_;
            say(help_text::wantsLocker(friendName(i)));
        };
        at(i).items().heardCabin = [this, i](const f3net::Cabin& c) { crew_.hear(i, c, now_); };
    }
}

// ------------------------------------------------------------------ quién está con uno

std::string HelpSignal::everyone() const {
    std::vector<std::string> names;
    for (int i = 0; i < kFriends; ++i)
        if (std::string who = friendName(i); !who.empty()) names.push_back(std::move(who));
    return help_text::all(names);
}

bool HelpSignal::othersHere(int i) const {
    for (int j = 0; j < kFriends; ++j)
        if (j != i && at(j).guestHere()) return true;
    return false;
}

std::string HelpSignal::friendName(int i) const {
    if (i && visit_.away()) return others_[i - 1].here ? others_[i - 1].name : "";
    return at(i).together() ? at(i).friendName() : "";
}

bool HelpSignal::friendPose(int i, f3net::Pose& out) const { return i && visit_.away() ? others_[i - 1].here && visit_.otherPose(out, i - 1) : at(i).friendPose(out); }
bool HelpSignal::friendPlace(int i, f3net::Pose& out) const { return i && visit_.away() ? others_[i - 1].here && visit_.otherPlace(out, i - 1) : at(i).friendPlace(out); }

bool HelpSignal::raise(const float hand[3], float reach) {
    if (visit_.fallen()) return false;
    for (int i = 0; i < kFriends; ++i) {
        f3net::Pose p;
        if (!friendDown(i) || !friendPose(i, p)) continue;
        if (hand[2] < p.feetZ || hand[2] > p.eye[2] + reach || std::hypot(hand[0] - p.eye[0], hand[1] - p.eye[1]) > reach) continue;
        if (visit_.away()) visit_.askRaise(i - 1);
        else at(i).raise();
        return true;
    }
    return false;
}

void HelpSignal::updateCabin(double now, bool aboard) {
    const bool guest = visit_.away();
    static_assert(CabinCrew::kMates == kFriends);
    CabinCrew::Mate mates[kFriends];
    for (int i = 0; i < kFriends; ++i) {
        f3net::Pose p;
        mates[i].here = !friendName(i).empty();
        mates[i].aboard = mates[i].here && friendPlace(i, p) && p.ride.on && p.ride.seat != f3net::Ride::kNone;
        mates[i].look = at(guest ? 0 : i).items().lookOnly();
        at(i).items().openLocker(!guest && at(i).guestHere() && at(i).link().friendRelayed() && room(i).friendHere() && saved(room(i).friendWho()));
    }
    crew_.send = [this](int to, const f3net::Cabin& c) { at(to).items().tellCabin(c); };
    crew_.wants = [this](int who) { say(help_text::wantsControls(friendName(who))); };
    crew_.update(guest, aboard, mates, now);
}

// El anfitrión le cuenta a cada invitado quiénes son los otros, cómo son y si tienen puesto el chat de voz. Dónde están va por su lado (heardFrom)
void HelpSignal::passOther() {
    using O = f3net::Other;
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        FriendVisit& to = at(i);
        const uint32_t self = to.guestHere() ? to.link().friendId() : 0;
        if (self != s.self) {
            s.self = self;
            for (Seat::Told& t : s.told) t = {};
        }
        if (!self) continue;
        for (int j = 0; j < kFriends; ++j) {
            if (j == i) continue;
            const FriendVisit& him = at(j);
            const int who = among(j, i);
            Seat::Told& t = s.told[who];
            const uint32_t id = him.guestHere() ? him.link().friendId() : 0;
            if (id != t.id) {
                const std::string name = him.friendName();
                to.sendOther(id ? O{O::Here, {name.begin(), name.end()}, who} : O{O::Gone, {}, who});
                t = {id, 0, -1};
            }
            if (!id) continue;
            if (const Seat& o = seats_[j]; o.lookNumber && o.lookNumber != t.look) t.look = o.lookNumber, to.sendOther({O::Look, f3net::packLook(o.look), who});
            if (const int v = him.friendVoice() == 1; v != t.voice) t.voice = v, to.sendOther({O::Voice, {uint8_t(v)}, who});
        }
    }
}

void HelpSignal::hearOther() {
    using O = f3net::Other;
    if (!visit_.away()) {
        for (int k = 0; k < kOthers; ++k) {
            Seat& s = seats_[1 + k];
            if (std::exchange(others_[k].here, false)) s.look = {}, s.lookNumber = 0, s.player->reset(), s.hearing = false;
            others_[k].voice = 0;
        }
        return;
    }
    for (const O& o : visit_.takeOther()) {
        Seat& s = seats_[1 + o.who];
        Third& him = others_[o.who];
        f3net::Look l;
        if (o.what == O::Here) {
            const std::string name = f3net::cleanName({o.bytes.begin(), o.bytes.end()});
            if (name.empty()) continue;
            him = {true, name, 0, false}, s.look = {}, s.lookNumber = 0;
            say(help_text::alsoHere(name));
        } else if (o.what == O::Gone && him.here) {
            him.here = him.down = false, him.voice = 0, s.look = {}, s.lookNumber = 0;
            say(help_text::otherLeft(him.name));
        } else if (o.what == O::Look && him.here && f3net::unpackLook(o.bytes, l)) {
            s.look = std::move(l), s.lookNumber = ++looks_;
        } else if (o.what == O::Voice) {
            him.voice = o.bytes[0];
        }
    }
}

// ------------------------------------------------------------------ Live Report

namespace {
constexpr struct { const char *name, *ref; } kAvatars[] = {{"MISTER BURKE", "MisterBurkeRef"}, {"EULOGY JONES", "EulogyJonesRef"}, {"MY CHARACTER", ""}};
}  // namespace

bool npcLook(const EsmFile& esm, const std::string& who, f3net::Look& out) {
    const Record* r = esm.byEditorId(who);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && r->type == fourcc("ACHR") && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("NAME") && s.size >= 4) {
                uint32_t base;
                std::memcpy(&base, s.data, 4);
                r = esm.byFormId(base);
                break;
            }
    ActorLook a;
    if (!r || r->type != fourcc("NPC_") || !readNpcLook(esm, *r, a)) return false;
    addRaceTone(esm, a);
    packFace(a, out);
    ItemDb db(esm);
    Inventory inv;
    for (const auto& [form, n] : db.contents(r->formId, 1))
        if (const ItemInfo* i = db.item(form); i && n > 0) inv.add(form, n);
    inv.autoEquip(db);
    out.outfit = inv.equippedArmor(db), out.weapon = 0;
    return !out.outfit.empty();
}

std::string HelpSignal::avatar() const { return kAvatars[avatar_].name; }

void HelpSignal::nextAvatar() {
    avatar_ = (avatar_ + 1) % std::size(kAvatars);
    write();
}

void HelpSignal::portDev(const std::string& key) {
    devKey_ = key;
    if (key.empty() || !cs_) return;
    cs_->saves.dev.on = [this] { return devOn_; };
    cs_->saves.dev.toggleOn = [this] { devMode(!devOn_); };
}

bool HelpSignal::devMode(bool on) {
    if (on == devOn_ || devKey_.empty()) return true;
    if (!on && debug_) return say(help_text::kDevAway), false;
    devOn_ = on;
    relay_.dev(on ? devKey_ : "");
    dev_ = on && desk_.available() && relay_.devKey().size() > 64;
    if (dev_) serveOn_ = true;
    else desk_.serve(now_, false, "", ""), told_.clear();  // a partir de aquí nadie más lo cierra
    badKeySaid_ = false;
    if (cs_) devRows();
    if (devChanged) devChanged(on);
    return true;
}

// Lo de PORT DEV que lleva el servidor; con el modo apagado, nada
void HelpSignal::devRows() {
    auto& d = cs_->saves.dev;
    if (!dev_) {
        d.avatar = d.serving = nullptr, d.nextAvatar = d.toggleServing = d.goToReport = d.unblock = nullptr;
        d.report = nullptr, d.dismiss = nullptr;
        return;
    }
    d.avatar = [this] { return avatar(); };
    d.nextAvatar = [this] { nextAvatar(); };
    d.serving = [this]() -> std::string { return !serveOn_ ? "OFF" : desk_.serving() ? "ON" : desk_.refused() ? "WRONG KEY" : "CONNECTING"; };
    d.toggleServing = [this] { serveOn_ = !serveOn_; };
    d.report = [this]() -> std::pair<std::string, std::string> {
        const f3net::LiveReport* r = visit_.together() || debug_ ? nullptr : desk_.report();
        return r ? std::pair(r->name, help_text::level(r->level) + "  " + r->place + "  " + r->version) : std::pair<std::string, std::string>();
    };
    d.goToReport = [this] { goToReport(); };
    d.dismiss = [this](bool forGood) { forGood ? desk_.block() : desk_.done(), told_.clear(); };
    d.unblock = [this] { desk_.unblock(); };
}

int HelpSignal::liveReport() {
    if (reporting_ || wantReport_) return 2;
    if (dev_ || !desk_.available() || !relay_.available() || (anyBusy() && !net_.raised()) || !world_) return 0;
    desk_.ask(now_, relay_.key());
    if (desk_.status() == f3net::Desk::Status::kClosed) return 0;
    return std::any_of(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == desk_.devWho(); }) ? 0 : 1;
}

void HelpSignal::toggleLiveReport() {
    using S = f3net::Desk::Status;
    if (reporting_) return endReport(help_text::kLiveCancelled);
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);
    if (together() || visit_.calling()) return say(help_text::kNotNow);
    if (desk_.status() == S::kBusy) return desk_.askAgain(), say(help_text::kLiveBusy);
    if (desk_.status() == S::kClosed) return say(help_text::kLiveClosed);
    // Lo mismo que mira el servidor, para no pedirle permiso y luego decir que no
    const std::string ours = f3net::publicList(data_), &his = desk_.list();
    if (ours != his) return say(ours.substr(ours.find('-') + 1) != his.substr(his.find('-') + 1) ? help_text::kLiveVersion : help_text::kLiveData);
    wantReport_ = true, wantUntil_ = now_ + kGoing;
}

void HelpSignal::launchReport() {
    f3net::Beacon b;
    if (reporting_ || together() || visit_.calling() || !world_ || !mine(*world_, b)) return say(help_text::kNotNow);
    if (net_.raised()) send(false, 1, false);  // la de ayuda y esta no van a la vez
    if (relay_.active()) relay_.leave();
    if (!net_.raise(b, true)) return say(help_text::kLiveOffline);
    visit_.forParty(false), visit_.openDoor(b.name);
    public_ = stranger_ = devCame_ = logSent_ = campaign_ = false, guests_ = 1, reporting_ = true, seats_[0].allowed.clear();
    visit_.lookOnly(true);
    relay_.publish("");
    net_.forgetOnline(), relay_.host();
    char at[96];
    std::snprintf(at, sizeof at, "%x\n%.0f\n%.0f\n%.0f", unsigned(b.place), double(b.pos[0]), double(b.pos[1]), double(b.pos[2]));
    relay_.report(f3net::publicList(data_) + "\n" + b.name + "\n" + std::to_string(cs_ ? cs_->level(CharacterSystem::kPlayerRef) : 1) + "\n" +
                  f3net::cleanName(world_->placeName(world_->playerCellId())) + "\n" + version_ + "\n" + at);
    say(help_text::kLiveSending);
}

void HelpSignal::endReport(const std::string& why) {
    if (!reporting_) return;
    reporting_ = false;
    visit_.closeDoor(), visit_.lookOnly(false);
    net_.lower();
    relay_.leave();
    desk_.askAgain();
    if (!why.empty()) say(why);
}

void HelpSignal::goToReport() {
    const f3net::LiveReport* r = desk_.report();
    if (!r) return say(help_text::kReportGone);
    if (together() || visit_.calling()) return say(help_text::kNotNow);
    if (!world_ || f3net::cleanName(world_->playerName()).empty()) return say(help_text::kNotYet);
    if (std::string why; !world_->canVisit(&why)) return say(why);
    const f3net::LiveReport to = *r;
    join(to.code);
    if (!relay_.joined()) return;
    stranger_ = debug_ = true, answered_ = to.name;
    theirAbout_.clear(), theirLog_.clear();
    goUntil_ = now_ + kGoing;
    say(help_text::answering(to.name));
}

void HelpSignal::askThere(int mark, uint32_t ref) {
    if (!debug_ || !visit_.away() || mark <= 0 || !ref) return;
    f3net::Debug d;
    d.number = uint32_t(mark), d.ref = ref;
    visit_.sendDebug(d);
}

void HelpSignal::updateReports(double now) {
    using D = f3net::Debug;
    // Port Dev: se le puede llamar mientras juega solo
    if (world_) playing_ = true;
    if (dev_) {
        desk_.serve(now, serveOn_ && playing_ && (debug_ || (!together() && !visit_.calling())), f3net::publicList(data_), relay_.devKey());
        if (debug_ && !relay_.joined() && !visit_.away() && !visit_.calling()) debug_ = false, desk_.done();
    }
    if (desk_.update(now)) {
        if (cs_) cs_->menus().pauseChanged();
        if (desk_.refused() && !std::exchange(badKeySaid_, true)) say(help_text::kBadKey);
        const f3net::LiveReport* r = dev_ ? desk_.report() : nullptr;
        if (r && r->code != told_) {
            told_ = r->code;
            if (world_) world_->radioSignal(true);
            say(help_text::reportFrom(r->name, r->level, r->place));
        } else if (!r && !told_.empty() && desk_.heard()) {
            told_.clear();
            if (!debug_) say(help_text::kReportGone);
        }
    }
    // El jugador: el permiso, en cuanto no haya otro menú delante
    if (wantReport_ && now > wantUntil_) wantReport_ = false;
    if (wantReport_ && world_ && world_->ask(help_text::kLiveAsk, {help_text::kLiveYes, help_text::kCancel}, [this](int i) { if (i == 0) launchReport(); }))
        wantReport_ = false;
    if (reporting_ && !net_.raised()) endReport("");
    const bool theirs = reporting_ && visit_.guestHere() && relay_.friendDev() && visit_.link().friendRelayed();
    if (theirs && !std::exchange(logSent_, true)) {
        D d;
        d.what = D::About, d.text = about ? about() : version_;
        visit_.sendDebug(d);
        const std::string all = logTail ? logTail() : "";
        const size_t most = f3net::kMaxDebugText * f3net::kMaxLogParts, from = all.size() > most ? all.size() - most : 0;
        d.what = D::Log, d.parts = uint8_t((all.size() - from + f3net::kMaxDebugText - 1) / f3net::kMaxDebugText);
        for (d.number = 0; d.number < d.parts; ++d.number) d.text = all.substr(from + d.number * f3net::kMaxDebugText, f3net::kMaxDebugText), visit_.sendDebug(d);
    }
    for (D& d : visit_.takeDebug()) {
        if (theirs && d.what == D::Ask && world_) {
            d.what = D::State, d.text = world_->refText(d.ref);
            visit_.sendDebug(d);
        } else if (debug_ && visit_.away() && d.what == D::State) {
            if (marked) marked(int(d.number), d.text);
        } else if (debug_ && visit_.away() && d.what == D::About) {
            theirAbout_ = d.text;
        } else if (debug_ && visit_.away() && d.what == D::Log) {
            if (theirLog_.size() != d.parts) theirLog_.assign(d.parts, "");
            theirLog_[d.number] = d.text;
            if (d.number + 1 < d.parts || !playerLog) continue;
            std::string all;
            for (const std::string& s : theirLog_) all += s;
            playerLog(visit_.plainName(), theirAbout_, all);
        }
    }
}

// ------------------------------------------------------------------

bool HelpSignal::mine(GameWorld& w, f3net::Beacon& out) const {
    out.name = f3net::cleanName(w.playerName());
    if (out.name.empty() && w.skipping()) out.name = help_text::kNoName;  // aún se lo está poniendo
    out.place = w.playerSpace(out.pos);
    out.data = data_, out.campaign = campaign_;
    // Por la red local se ocupan primero las plazas de más: la otra es la que tiene el código
    out.door = 0;
    for (int i = kFriends; i-- && !out.door && !w.inCharGen();) out.door = at(i).door();
    return !out.name.empty() && out.place && !w.visiting();
}

void HelpSignal::toggle(int guests, bool campaign) { send(false, guests, campaign); }
void HelpSignal::togglePublic(int guests, bool campaign) { send(true, guests, campaign); }

// El que ya lleva otro, no
bool HelpSignal::mayPick(int i, const Campaign::Member& m) const {
    for (int j = 0; j < kFriends; ++j)
        if (j != i && at(j).member() == m.id && at(j).link().friendId()) return false;
    return true;
}

void HelpSignal::askGuests(bool open) {
    f3net::Beacon b;
    if (net_.raised()) return send(open, 1, false);
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);
    wantMode_ = 0, wantBeacon_ = open ? 2 : 1, beaconUntil_ = now_ + kGoing;
    askHowMany(now_);
}

// En cuanto no haya otro menú delante
void HelpSignal::askHowMany(double now) {
    if (!wantBeacon_ || !world_) return;
    if (wantMode_ >= 0 && now > beaconUntil_) return wantBeacon_ = 0, say(help_text::kNotNow);
    if (wantMode_ < 0) {  // preguntado: si se lo ha quitado de delante sin contestar, no quiere
        if (!world_->menuOpen()) wantBeacon_ = 0;
        return;
    }
    if (!wantMode_) {
        const bool asked = world_->ask(help_text::kMode, {help_text::kModeVisit, help_text::kModeParty, help_text::kCancel}, [this](int i) {
            if (i != 0 && i != 1) return void(wantBeacon_ = 0);
            wantMode_ = i + 1;
            beaconUntil_ = now_ + kGoing;
            askHowMany(now_);
        });
        if (asked) wantMode_ = -1;
        return;
    }
    std::vector<std::string> sizes;
    for (int i = 1; i <= kFriends; ++i) sizes.push_back(help_text::players(1 + i));
    sizes.push_back(help_text::kCancel);
    if (world_->ask(help_text::kHowMany, sizes, [this, open = wantBeacon_ == 2, party = wantMode_ == 2](int i) {
            if (i >= 0 && i < kFriends && !net_.raised() && !together()) send(open, 1 + i, party);
        })) wantBeacon_ = 0;
}

void HelpSignal::send(bool open, int guests, bool campaign) {
    if (net_.raised()) {
        public_ = campaign_ = false, guests_ = 1;
        closeDoors();
        net_.lower();
        for (int i = 1; i < kFriends; ++i) room(i).leave();
        if (relay_.hosting()) relay_.leave();
        if (std::exchange(reporting_, false)) visit_.lookOnly(false);
        say(help_text::kTakenBack);
        return;
    }
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);  // aún sin nombre (el nacimiento)
    open = open && !campaign;  // la campaña, solo con código o para los amigos guardados
    campaign_ = b.campaign = campaign;
    const bool ok = net_.raise(b);
    if (!ok) campaign_ = false;
    if (ok) {
        guests_ = std::clamp(guests, 1, kFriends);
        for (int i = 0; i < guests_; ++i) at(i).forParty(campaign), at(i).openDoor(b.name);
        mine(*world_, b);  // ya con la puerta abierta
        public_ = open, stranger_ = unlisted_ = false;
        kicked_.clear();
        for (int i = 0; i < kFriends; ++i) seats_[i].idleAt = now_, seats_[i].allowed.clear(), at(i).items().askFirst(open);
        relay_.publish(open || campaign ? card(*world_, b) : "");
        if (!relay_.hosting() || open || campaign) net_.forgetOnline(), relay_.host();
    }
    say(!ok ? help_text::kNoNetwork : campaign ? help_text::kPartySent : open ? help_text::kPublicSent : help_text::kSent);
}

void HelpSignal::enterCode() {
    if (!askCode) return;
    if (!world_) return say(help_text::kNotYet);  // a una campaña se puede ir aún sin nombre: lo que no, se ve al encontrarla
    askCode([this](const std::string& typed) { joinCode(typed); });
}

void HelpSignal::joinCode(const std::string& typed) {
    if (together() || visit_.calling()) return say(help_text::kNotNow);
    if (f3net::cleanCode(typed).empty()) return say(help_text::nobody(typed));
    stranger_ = false;
    join(f3net::cleanCode(typed));
    if (relay_.joined()) say(help_text::kCalling);
}

void HelpSignal::join(const std::string& code) {
    if (net_.raised()) toggle();  // quien va a ayudar no pide ayuda
    if (debug_) debug_ = false, desk_.done();
    net_.forgetOnline();
    typed_ = code, goUntil_ = -1;
    relay_.join(typed_);
}

void HelpSignal::answerPublic(size_t i) {
    if (i >= list_.all().size()) return;
    const f3net::PublicBeacon b = list_.all()[i];
    if (together() || visit_.calling()) return say(help_text::kNotNow);
    if (!world_ || (!b.campaign && f3net::cleanName(world_->playerName()).empty())) return say(help_text::kNotYet);
    // Si no va a poder ir, que no ocupe el sitio de otro
    if (std::string why; goAtOnce && !world_->canVisit(&why, b.campaign)) return say(why);
    stranger_ = !b.campaign, answered_ = b.name;  // las campañas de la lista son de amigos
    join(b.code);
    if (!relay_.joined()) return;
    say(help_text::answering(b.name));
    if (goAtOnce) goUntil_ = now_ + kGoing;
}

// Líneas, como las quiere servidor/salas.js
std::string HelpSignal::card(GameWorld& w, const f3net::Beacon& b) const {
    std::string s = f3net::publicList(data_) + "\n" + b.name + "\n" + std::to_string(cs_ ? cs_->level(CharacterSystem::kPlayerRef) : 1) + "\n" +
                    (w.hunt().on() ? hunt_text::kTitle : f3net::cleanName(w.placeName(w.playerCellId()))) + "\n";  // de cacería, para qué es
    // Con más plazas, que la primera esté cogida no la cierra: si queda otra, lo sabe el servidor
    s += !w.inCharGen() && (visit_.door() || (guests_ > 1 && visit_.link().friendRelayed())) ? "0" : "1";
    if (campaign_) s += "\n*campaign";
    for (const std::string& who : kicked_) s += "\n" + who;
    for (const auto& [who, name] : blocked_) s += "\n" + who;
    for (const auto& entry : contacts_) s += "\n+" + entry.first;
    return s;
}

void HelpSignal::allowItems(bool yes) {
    for (int i = 0; i < kFriends; ++i)
        if (at(i).guestHere()) at(i).items().askFirst(!yes), seats_[i].allowed = yes ? room(i).friendWho() : "";
    say(help_text::allowed(everyone(), yes));
}

void HelpSignal::block(int i) {
    const std::string who = at(i).link().friendRelayed() ? room(i).friendWho() : "", name = at(i).plainName();
    if (!isStranger(i)) return;
    if (!who.empty()) {
        blocked_.erase(std::remove_if(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == who; }), blocked_.end());
        if (blocked_.size() >= kMostBlocked) blocked_.erase(blocked_.begin());
        contacts_.erase(who), metas_.erase(who);
        blocked_.push_back({who, name});
        write();
    }
    if (othersHere(i)) {  // los otros se quedan, y la plaza queda libre
        at(i).closeDoor(), at(i).openDoor(f3net::cleanName(world_ ? world_->playerName() : ""));
        cardAt_ = -100;
        say(help_text::left(name));
    } else goBack();
    if (!who.empty()) say(help_text::blocked(name));
}

void HelpSignal::unblockAll() {
    blocked_.clear();
    write();
    say(help_text::kUnblocked);
}

bool HelpSignal::saved(const std::string& who) const { return contacts_.count(who) != 0; }

void HelpSignal::changeFriend(const std::string& who, const std::string& name) {
    if (who.size() != 16 || who.find_first_not_of("0123456789abcdef") != std::string::npos || file_.empty()) return;
    if (contacts_.erase(who)) metas_.erase(who), say("Removed " + name + " from saved friends.");
    else {
        if (contacts_.size() >= kContacts) return say("Friends list full. Remove a saved friend first.");
        if (std::any_of(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == who; })) return;
        contacts_[who] = f3net::cleanName(name);
        for (int i = 0; i < kFriends; ++i)
            if (!seats_[i].friendMeta.empty() && who == room(i).friendWho()) metas_[who] = seats_[i].friendMeta;
        say("Saved " + name + ". Add each other to highlight public beacons.");
    }
    write();
}

void HelpSignal::shareMeta() {
    if (!together()) return;
    auto send = [this] {
        std::vector<std::string> who;
        for (int i = 0; i < kFriends; ++i)
            if (at(i).together()) at(i).sendMeta(meta_), seats_[i].metaSent = true, who.push_back(friendName(i));
        if (!who.empty()) say(help_text::metaSent(help_text::all(who), meta_));  // si no, se han ido mientras se escribía
    };
    bool some = false;
    for (int i = 0; i < kFriends; ++i) some |= at(i).together() && !seats_[i].metaSent;
    if (!meta_.empty() && some) return send();
    if (!askMeta) return;
    askMeta(meta_, [this, send](const std::string& typed) {  // la primera vez, o para corregirlo
        const std::string name = f3net::cleanMeta(typed);
        if (name.empty()) return say(help_text::kMetaBad);
        meta_ = name;
        write();
        send();
    });
}

void HelpSignal::updateMeta() {
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        FriendVisit& v = at(i);
        if (!v.together()) s.metaSent = false, s.friendMeta.clear();
        if (!v.busy()) s.metaIn.clear();
        if (const std::string got = v.takeMeta(); !got.empty()) s.metaIn = got;
        if (!v.together() || s.metaIn.empty()) continue;
        const std::string name = std::exchange(s.metaIn, {});
        if (name == s.friendMeta) continue;
        s.friendMeta = name;
        const std::string& who = room(i).friendWho();
        if (v.link().friendRelayed() && saved(who)) metas_[who] = name, write();
        if (now_ - s.metaAt < 5) continue;  // que no pueda llenar la vista de avisos
        s.metaAt = now_;
        say(help_text::metaOf(v.friendName(), name));
    }
}

float voiceGain(const float from[3], const float at[3]) {
    const float d = std::hypot(from[0] - at[0], from[1] - at[1], from[2] - at[2]);
    return 1.4f * std::clamp(1.0f - (d - 350) / 4000, 0.5f, 1.0f);
}

bool HelpSignal::hears(int i) const {
    if (!voice_) return false;
    return i && visit_.away() ? others_[i - 1].here && others_[i - 1].voice == 1 : at(i).together() && at(i).friendVoice() == 1;
}

void HelpSignal::toggleVoice() {
    if (!together()) return;
    voice_ = !voice_, micOn_ = true;
    micSaid_ = Mic::kOff;
    bool strangers = false;
    for (int i = 0; i < kFriends; ++i) strangers |= at(i).together() && withStranger(i);
    if (!strangers) voiceKept_ = voice_, write();
    for (int i = 0; i < kFriends; ++i) at(i).sendVoiceOn(voice_);
    if (!voice_) return;
    for (int i = 0; i < kFriends; ++i) {
        if (!at(i).together()) continue;
        if (at(i).friendVoice() < 0) say(help_text::voiceOld(friendName(i)));
        else if (!at(i).friendVoice()) say(help_text::voiceWaiting(friendName(i)));
    }
}

void HelpSignal::updateVoice(double now) {
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        FriendVisit& v = at(i);
        if (i && visit_.away()) continue;             // del otro invitado, más abajo
        const uint32_t with = v.together() ? v.link().friendId() : 0;
        if (with != s.voiceWith) {                    // ha llegado, se ha ido, o ha vuelto a entrar
            s.voiceWith = with, s.heardVoice = -1, s.hearing = false;
            s.player->reset();
            bool alone = true;
            for (int j = 0; j < kFriends; ++j) alone = alone && (j == i || !seats_[j].voiceWith);
            if (alone) sender_.reset(), micSaid_ = Mic::kOff;
            if (with && alone) {
                // En la campaña se entra hablando: para entenderse mientras cada uno hace su ficha
                voice_ = (voiceKept_ && !withStranger(i)) || debugVisitor() || v.party(), micOn_ = true;
                if (v.party()) say(help_text::kVoiceParty);
            } else if (with && voice_ && withStranger(i) && !v.party()) {  // estaba puesto para el otro: con un desconocido, que lo decida el jugador
                voice_ = false;
                for (int j = 0; j < kFriends; ++j) if (j != i) at(j).sendVoiceOn(false);
                say(help_text::voiceNew(friendName(i)));
            }
            if (with) v.sendVoiceOn(voice_);
            else if (alone) voice_ = false;
        }
        // Se dice al empezar y al acabar; quien lo pide sin que se le haya abierto, como mucho cada minuto
        if (const int theirs = with ? v.friendVoice() : -1; theirs != s.heardVoice) {
            const bool had = s.heardVoice == 1;
            s.heardVoice = theirs;
            if (theirs == 1 && !voice_ && now - s.voiceSaid > 60) s.voiceSaid = now, say(help_text::voiceAsks(friendName(i)));
            if (theirs == 0 && had && voice_) say(help_text::voiceOff(friendName(i)));
        }
    }
    bool linked = false;
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        const bool on = hears(i);
        linked |= on;
        if (on == s.hearing) continue;
        s.hearing = on, s.player->reset();
        if (on) say(help_text::voiceBoth(friendName(i)));
        if (log) log(on ? "voz: abierta" : "voz: cerrada");
    }
    if (!linked) sender_.reset();
    // El micrófono se abre solo cuando hay quien escuche
    const Mic was = mic_;
    mic_ = microphone ? microphone(linked && micOn_) : Mic::kOff;
    if (mic_ != was && was == Mic::kOn) sender_.reset();
    if ((mic_ == Mic::kDenied || mic_ == Mic::kFailed) && mic_ != micSaid_) micSaid_ = mic_, say(mic_ == Mic::kDenied ? help_text::kMicDenied : help_text::kMicFailed);
    if (mic_ == Mic::kOn && hearMic) {
        int16_t buf[2048];
        int rate = f3net::kVoiceRate;
        for (int i = 0; i < 16; ++i) {
            const size_t n = hearMic(buf, std::size(buf), rate);
            if (linked && micOn_) sender_.feed(buf, n, rate);
            if (n < std::size(buf)) break;
        }
        // La del invitado va al anfitrión, y él se la pasa al otro
        for (std::vector<f3net::VoiceFrame> f; linked && !(f = sender_.take()).empty();)
            for (int i = 0; i < kFriends; ++i)
                if (at(i).away() || hears(i)) at(i).sendVoice(f);
    }
    for (int i = 0; i < kFriends; ++i)
        for (const f3net::VoiceFrame& f : i && visit_.away() ? visit_.takeOtherVoice(i - 1) : at(i).takeVoice())
            if (hears(i)) seats_[i].player->push(f);
}

// Primera línea: estas gafas. ~, que se quiere el chat de voz con los amigos. Un + distingue a los amigos de los bloqueados; @, el nombre de Meta propio, y =, el de un amigo.
void HelpSignal::remember(const std::string& file) {
    auto hex = [](const std::string& s, size_t n) { return s.size() == n && s.find_first_not_of("0123456789abcdef") == std::string::npos; };
    file_ = file, id_.clear(), blocked_.clear(), contacts_.clear(), metas_.clear(), meta_.clear(), voiceKept_ = false;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    if (std::getline(in, line) && hex(line, 32)) id_ = line;
    while (std::getline(in, line)) {
        if (line.size() > 18 && line[0] == '+' && line[17] == ' ' && hex(line.substr(1, 16), 16) && contacts_.size() < kContacts)
            contacts_[line.substr(1, 16)] = f3net::cleanName(line.substr(18));
        else if (!line.empty() && line[0] == '@')
            meta_ = f3net::cleanMeta(line.substr(1));
        else if (line.compare(0, 8, "~avatar ") == 0)
            avatar_ = size_t(std::clamp(std::atoi(line.c_str() + 8), 0, int(std::size(kAvatars)) - 1));
        else if (line == "~voice")
            voiceKept_ = true;
        else if (line.size() > 18 && line[0] == '=' && line[17] == ' ' && contacts_.count(line.substr(1, 16)) && !f3net::cleanMeta(line.substr(18)).empty())
            metas_[line.substr(1, 16)] = f3net::cleanMeta(line.substr(18));
        else if (line.size() > 17 && line[16] == ' ' && hex(line.substr(0, 16), 16) && blocked_.size() < kMostBlocked)
            blocked_.push_back({line.substr(0, 16), f3net::cleanName(line.substr(17))});
    }
    for (const auto& b : blocked_) contacts_.erase(b.first), metas_.erase(b.first);
    if (id_.empty()) {
        uint8_t b[16];
        f3net::randomBytes(b, sizeof b);
        for (const uint8_t x : b) id_ += "0123456789abcdef"[x >> 4], id_ += "0123456789abcdef"[x & 15];
        write();
    }
    relay_.identity(id_);
}

void HelpSignal::write() const {
    if (file_.empty()) return;
    std::ofstream out(file_, std::ios::binary | std::ios::trunc);
    out << id_ << "\n";
    if (!meta_.empty()) out << "@" << meta_ << "\n";
    if (avatar_) out << "~avatar " << avatar_ << "\n";
    if (voiceKept_) out << "~voice\n";
    for (const auto& [who, name] : contacts_) out << "+" << who << " " << name << "\n";
    for (const auto& [who, name] : metas_) out << "=" << who << " " << name << "\n";
    for (const auto& [who, name] : blocked_) out << who << " " << name << "\n";
}

void HelpSignal::updateOnline(double now) {
    for (f3net::Relay& r : rooms_) r.log = log;
    // Las plazas de más, mientras no las tenga alguien de la red local
    for (int i = 1; i < kFriends; ++i) {
        const std::string code = i < guests_ && relay_.hosting() && (!at(i).link().friendId() || at(i).link().friendRelayed()) ? relay_.code() : "";
        if (code != seatOf_[i] || (!code.empty() && !room(i).active())) {
            room(i).leave();
            seatOf_[i] = code;
            if (!code.empty()) room(i).hostSeat(relay_, i);
        }
        // La sala se cierra un poco después que esas plazas: con ella el servidor las cierra todas, y se perdería la despedida
        if (room(i).active()) secondAt_ = now;
    }
    if (relay_.hosting() && !net_.raised() && !guestHere() && now - secondAt_ > 0.5) relay_.leave();
    if (relay_.joined()) {  // mientras se siga su baliza, o se esté allí
        const auto& f = net_.found();
        if (!relay_.in() || net_.scanning() || visit_.busy() || std::any_of(f.begin(), f.end(), [](const Beacons::Found& o) { return o.at.relayed(); })) usedAt_ = now;
        if (now - usedAt_ > 5) relay_.leave();
        // Su baliza puede seguir, para otro: quien ha vuelto no le ocupa el sitio
        if (homeAt_ >= 0 && !visit_.busy() && now - homeAt_ > 1) relay_.leave(), net_.forgetOnline();
        // Tampoco se va con quien se ha bloqueado
        if (std::any_of(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == relay_.friendWho(); })) {
            relay_.leave(), net_.forgetOnline();
            say(help_text::kPublicGone);
        }
    }
    if (homeAt_ >= 0 && (!relay_.joined() || visit_.busy())) homeAt_ = -1;
    // Quien entra en una sala pública y no viene ocupa el sitio de otro
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        f3net::Relay& r = room(i);
        if (!public_ || !r.hosting() || !r.friendHere() || at(i).guestHere()) s.idleAt = now;
        if (now - s.idleAt > kIdler) {
            s.idleAt = now;
            if (!i && !room(1).friendHere() && !room(2).friendHere()) relay_.host();
            else if (!r.friendWho().empty()) kicked_.push_back(r.friendWho()), cardAt_ = -100;  // con otro dentro, solo a ese
        }
        r.allowDirect(r.hosting() ? (!public_ && !reporting_) || at(i).guestHere() : !stranger_ || visit_.away());
        r.update(now);
        at(i).friendIsDev(r.friendDev() && (!at(i).link().friendId() || at(i).link().friendRelayed()));
    }
    // El servidor puede anunciar un cambio de visitante en este mismo fotograma.
    // Revisar el permiso antes de entregar las peticiones de objetos a la visita.
    for (int i = 0; i < kFriends; ++i)
        if (public_ && room(i).hosting() && room(i).friendWho() != seats_[i].allowed) at(i).items().askFirst(true);
    if (list_.update(now)) {
        if (relay_.hosting()) list_.forget(relay_.code());
        list_.friendsFirst([this](const std::string& who) { return saved(who); });
        if (cs_) cs_->menus().publicChanged();
    }
    for (int i = 1; i < kFriends; ++i)
        for (const f3net::Relay::Event e : room(i).takeEvents())
            if (e == f3net::Relay::Event::kHere) hearComing(i);
    for (const f3net::Relay::Event e : relay_.takeEvents()) {
        using E = f3net::Relay::Event;
        const bool host = relay_.hosting();
        switch (e) {
            case E::kIn:
                if (host && reporting_) break;
                if (host && campaign_ && world_ && world_->skipping() && world_->ask(help_text::campaignCode(relay_.code()), {help_text::kCreate}, [](int) {})) break;
                if (host) say(public_ ? std::string(help_text::kPublicOn) : help_text::code(relay_.code()));
                else usedAt_ = now, net_.scan(now);
                break;
            case E::kNoServer:
                if (reporting_) endReport(help_text::kLiveOffline);
                else say(host ? help_text::kNoServer : help_text::kNoInternet);
                break;
            case E::kNobody: say(debug_ ? std::string(help_text::kReportGone) : stranger_ ? std::string(help_text::kPublicGone) : help_text::nobody(typed_)); break;
            case E::kFull: say(stranger_ ? help_text::full(answered_) : help_text::codeFull()); break;
            case E::kHere: hearComing(0); break;
            case E::kReportOk: say(help_text::kLiveSent); break;
            case E::kReportBusy: endReport(help_text::kLiveBusy); break;
            case E::kReportClosed: endReport(help_text::kLiveClosed); break;
            case E::kReportOther: endReport(help_text::kLiveData); break;
            case E::kReportWait: endReport(help_text::liveWait(relay_.reportWait())); break;
            case E::kReportNo: endReport(devCame_ ? help_text::kLiveOver : help_text::kLiveNo); break;
            case E::kReportOff: endReport(help_text::kLiveOff); break;
            case E::kUnlisted:
                if (!std::exchange(unlisted_, true)) say(help_text::kUnlisted);
                break;
        }
    }
}

void HelpSignal::hearComing(int i) {
    Seat& s = seats_[i];
    const std::string& who = room(i).friendWho();
    // Quien vuelve de un corte no es otra visita
    if (at(i).guestHere() || (who == s.toldWho && now_ - s.toldAt < 60)) return;
    s.toldWho = who, s.toldAt = now_;
    if (log) log("baliza: alguien responde");
    if (world_) world_->radioSignal(true);
    const auto c = contacts_.find(who);
    say(reporting_ ? std::string(help_text::kLiveComing) : help_text::coming(c == contacts_.end() ? (room(i).friendDev() ? "The Port Dev" : "") : c->second));
}

bool HelpSignal::travelTo(uint32_t id) {
    if (id == kReportMark) return goToReport(), debug_;
    auto no = [&](const std::string& s) { return say(s), false; };
    if (!world_ || visit_.away() || visit_.calling()) return false;
    if (guestHere()) return no(help_text::kNotNow);  // con un invitado no se le deja solo
    std::string why;
    for (const Beacons::Found& f : net_.found()) {
        if (f.id != id) continue;
        if (!world_->canVisit(&why, f.beacon.campaign)) return no(why);
        if (f.beacon.campaign && f.beacon.door) return leaveFor(id, f.beacon.name, false, true), true;  // con quién, al llegar su mundo
        if (f3net::cleanName(world_->playerName()).empty()) return no(help_text::kNotYet);
        if (!f.beacon.door) return no(help_text::closed(f.beacon.name));
        if (debug_) return leaveFor(id, f.beacon.name, true), true;  // a mirar, con el suyo, que vuelve como se fue
        asking_ = true, askFor_ = id, askName_ = f.beacon.name, askUntil_ = now_ + kGoing;
        return true;
    }
    return no(help_text::kNotNow);
}

void HelpSignal::askWho(double now) {
    if (!asking_ || !world_) return;
    if (now > askUntil_) return asking_ = false, say(help_text::kNotNow);
    const std::vector<uint8_t> hero = visit_.hero ? visit_.hero() : std::vector<uint8_t>();
    std::vector<std::string> who = {help_text::own(world_->playerName(), cs_ ? cs_->level(CharacterSystem::kPlayerRef) : 1),
                                    help_text::traveler(GameWorld::onlineName(hero), GameWorld::onlineLevel(hero)), help_text::kCancel};
    const bool shown = world_->ask(help_text::who(askName_), who, [this, id = askFor_, name = askName_](int i) {
        if (i == 0 || i == 1) return leaveFor(id, name, i == 0);
        if (stranger_ && relay_.joined()) relay_.leave(), net_.forgetOnline();  // que no ocupe el sitio de otro
    });
    if (shown) asking_ = false;
}

void HelpSignal::leaveFor(uint32_t id, const std::string& name, bool own, bool campaign) {
    std::string why;
    if (!world_ || std::any_of(visits_, visits_ + kFriends, [](const FriendVisit& v) { return v.busy() && !v.door(); })) return say(help_text::kNotNow);
    if (!world_->canVisit(&why, campaign)) return say(why);
    for (const Beacons::Found& f : net_.found()) {
        if (f.id != id) continue;
        if (!f.beacon.door) return say(help_text::closed(name));
        std::string me = own || campaign || !visit_.hero ? std::string() : f3net::cleanName(GameWorld::onlineName(visit_.hero()));
        if (me.empty()) me = f3net::cleanName(world_->playerName());
        if (me.empty()) me = help_text::kNoName;
        closeDoors(), net_.lower(), guests_ = 1;  // quien va a ayudar no pide ayuda
        say(help_text::traveling(name));
        return visit_.travel(name, {f.at.ip, f.beacon.door}, me, own, debug_, campaign);
    }
    say(help_text::noAnswer(name));  // la ha quitado mientras se elegía
}

// A la baliza elegida en la lista, en cuanto se sabe dónde está. Si no se puede, queda en el mapa y se dice cómo ir
void HelpSignal::goToBeacon(double now) {
    if (goUntil_ < 0) return;
    if (!relay_.joined()) return void(goUntil_ = -1);  // ya no está, o no hay sitio: ya se ha dicho
    for (const Beacons::Found& f : net_.found()) {
        if (!f.at.relayed() || (!f.beacon.door && now < goUntil_)) continue;
        goUntil_ = -1;
        if (!travelTo(f.id)) say(help_text::found(f.beacon.name));
        return;
    }
    if (now >= goUntil_) goUntil_ = -1, say(help_text::noAnswer(answered_));
}

void HelpSignal::goBack() {
    if (visit_.away()) return visit_.goBack();
    if (!guestHere()) return;
    if (reporting_) return endReport(help_text::kLiveOver);
    const std::string who = everyone();
    const bool many = std::count_if(visits_, visits_ + kFriends, [](const FriendVisit& v) { return v.guestHere(); }) > 1;
    closeDoors();
    net_.lower();
    guests_ = 1, campaign_ = false;
    if (world_ && world_->campaign.id) world_->autosaveSoon();
    say(help_text::left(who, many));
}

void HelpSignal::news(int i, FriendVisit::News n, const std::string& why) {
    using N = FriendVisit::News;
    const std::string who = at(i).friendName();
    if (n == N::kGuestHere || n == N::kGuestLeft || n == N::kGuestLost || n == N::kGuestFell) {
        if (log) log(n == N::kGuestHere ? "baliza: ha llegado" : "baliza: ya no está");
        if (world_) world_->radioSignal(n == N::kGuestHere);
    }
    switch (n) {
        case N::kNoAnswer: return say(help_text::noAnswer(who));
        case N::kWait: return say(help_text::waiting(who));
        case N::kVersion: return say(help_text::kVisitVersion);
        case N::kData: return say(help_text::kVisitData);
        case N::kBusy: return say(help_text::full(who));
        case N::kFailed: return say(help_text::kFailed);
        case N::kBadMoment: return say(why.empty() ? help_text::kNotNow : why);
        case N::kArrived:
            say(help_text::arrived(who));
            if (world_ && world_->makingHero()) say(world_->together ? help_text::kMakeParty : help_text::kMakeHero);
            return;
        case N::kBack: return homeAt_ = now_, say(help_text::kHome);
        case N::kEnded: return homeAt_ = now_, say(help_text::ended(who));
        case N::kLostHost: return say(help_text::cut(who));
        case N::kGuestHere:
            if (reporting_) return devCame_ = true, say(help_text::liveHere(who));
            say(campaign_ ? help_text::partyHere(who) : help_text::here(who));
            if (const int left = freeSeats()) say(help_text::stillOpen(left));
            return;
        case N::kGuestLeft:  // ya ha ayudado. En un corte la baliza sigue, para que pueda volver, y también si queda el otro
            if (reporting_) return endReport(help_text::kLiveOver);
            say(help_text::left(who));
            if (campaign_) return;  // su sitio, para cuando vuelva
            for (int j = 0; j < guests_; ++j)
                if (j != i && at(j).link().friendId()) return;
            closeDoors();
            net_.lower();
            guests_ = 1;
            return;
        case N::kGuestLost: return say(help_text::dropped(who));
        case N::kFell: return say(help_text::kFell);
        case N::kNobody:  // que no ocupe el sitio de otro
            if (relay_.joined()) relay_.leave(), net_.forgetOnline();
            return;
        case N::kTaken: return say(help_text::kTaken);
        case N::kDowned: return say(help_text::kDowned);
        case N::kRaised: return say(help_text::kRaised);
        case N::kAgain: return say(help_text::kAgain);
        case N::kGuestFell: return say(help_text::fell(who));  // la baliza sigue: puede volver
    }
}

// Cada uno le dice al otro cómo es, al encontrarse y cuando cambia de ropa, de arma o de cara
void HelpSignal::updateLook(double now) {
    for (int i = 0; i < kFriends; ++i) {
        Seat& s = seats_[i];
        FriendVisit& v = at(i);
        if (i && visit_.away()) continue;  // el otro invitado: hearOther
        if (!v.together()) {
            s.look = {}, s.lookNumber = 0, s.toldLook.clear();
            continue;
        }
        if (const auto bytes = v.takeLook(); !bytes.empty())
            if (f3net::Look l; f3net::unpackLook(bytes, l)) {
                s.look = std::move(l), s.lookNumber = ++looks_;
                v.callFriend(s.look.name);
            }
        if (!myLook_.empty() && s.toldLook != myLook_) v.sendLook(myLook_), s.toldLook = myLook_;
    }
    if (!together()) {
        myLook_.clear(), lookAt_ = -100;
        return;
    }
    if (!world_ || !cs_ || now - lookAt_ < 0.5 || world_->makingHero()) return;
    lookAt_ = now;
    f3net::Look l;
    l.name = world_->playerName();
    FaceState::get().ensurePlayer(cs_->esm());
    ActorLook a;
    if (!FaceState::get().lookFor(cs_->esm(), kFacePlayerNpc, a)) return;
    packFace(a, l);
    l.outfit = cs_->playerOutfit(), l.weapon = cs_->playerWeapon();
    if (debugVisitor() && *kAvatars[avatar_].ref) {
        if (avatarReady_ != int(avatar_)) {
            avatarReady_ = int(avatar_), avatarLook_ = {};
            if (!npcLook(cs_->esm(), kAvatars[avatar_].ref, avatarLook_) && log) log(std::string("Port Dev: no se puede vestir de ") + kAvatars[avatar_].name);
        }
        if (avatarLook_.race) avatarLook_.name = l.name, l = avatarLook_;
    }
    myLook_ = f3net::packLook(l);
    for (int i = 0; i < kFriends; ++i)
        if (at(i).together() && seats_[i].toldLook != myLook_) at(i).sendLook(myLook_), seats_[i].toldLook = myLook_;
}

ActorLook lookOf(const f3net::Look& l) {
    ActorLook a;
    a.race = l.race, a.hair = l.hair, a.eyes = l.eyes, a.female = l.female, a.hasHairColor = l.hasHairColor;
    a.headParts = l.headParts;
    std::copy(l.hairColor, l.hairColor + 3, a.hairColor);
    a.hasFace = l.hasFace && l.face.size() == f3net::kFaceNumbers;
    a.withRace = true;  // la cara de un jugador ya lleva la raza
    if (a.hasFace) {
        std::copy_n(l.face.data(), kFaceGS, a.face.gs);
        std::copy_n(l.face.data() + kFaceGS, kFaceGA, a.face.ga);
        std::copy_n(l.face.data() + kFaceGS + kFaceGA, kFaceTS, a.face.ts);
    }
    return a;
}

void HelpSignal::detect() {
    if (net_.scanning()) return;
    net_.scan(now_);
    if (net_.scanning()) say(help_text::kLooking);
}

void HelpSignal::update(double now, GameWorld* w, bool ready, const f3net::Pose* mine_) {
    now_ = now;
    world_ = w;
    net_.log = log;
    for (FriendVisit& v : visits_) v.log = log;
    if (w && !w->inviteFriends && relay_.available()) {  // saltándose el Refugio (skip_vault.cpp)
        w->inviteFriends = [this] {
            if (net_.raised() || together() || visit_.calling()) return;
            wantMode_ = 2, wantBeacon_ = 1, beaconUntil_ = codeUntil_ = now_ + kGoing;
            askHowMany(now_);
        };
        w->inviting = [this] { return wantBeacon_ || (campaign_ && relay_.hosting() && !relay_.in() && now_ < codeUntil_); };
    }
    if (w && !w->visiting()) {
        w->together = campaign_ && (net_.raised() || guestHere());
        while (w->together && !w->campaign.id) f3net::randomBytes(reinterpret_cast<uint8_t*>(&w->campaign.id), sizeof w->campaign.id);
    }
    updateOnline(now);
    updateReports(now);
    askWho(now);
    askHowMany(now);
    // Lo de estar juntos lo cuenta uno: el primero, o si solo ha bebido otro, ese
    int first = 0;
    for (int i = kFriends; i--;)
        if (at(i).guestHere()) first = i;
    for (int i = 0; i < kFriends && w && !w->guestDrunk(first); ++i)
        if (at(i).guestHere() && w->guestDrunk(i)) first = i;
    for (int i = 0; i < kFriends; ++i) at(i).leads(i == first), at(i).update(now, w, ready, mine_);
    updateMeta();
    updateLook(now);
    passOther();
    hearOther();
    updateVoice(now);
    f3net::Beacon b;
    if (w && net_.raised() && mine(*w, b)) {
        for (int i = 0; i < kFriends; ++i) net_.door(i, w->inCharGen() ? uint16_t(0) : at(i).door());
        net_.move(b);
        if ((public_ || campaign_) && relay_.hosting() && now - cardAt_ > 1) cardAt_ = now, relay_.publish(card(*w, b));
    }
    net_.update(now);
    for (f3net::Relay& r : rooms_) r.flush(now);

    if (!w) return;  // lo que haya pasado se dice cuando vuelva a haber partida
    f3net::Pose there[kFriends];
    bool with[kFriends];
    for (int i = 0; i < kFriends; ++i) with[i] = friendPlace(i, there[i]);
    std::vector<GameWorld::Friend> all;
    for (const Beacons::Found& f : net_.found()) {
        bool seen = false;
        for (int i = 0; i < kFriends; ++i) seen |= with[i] && f.beacon.name == friendName(i);
        if (seen) continue;  // ya se le ve a él
        GameWorld::Friend g;
        g.id = f.id, g.name = f.beacon.name, g.space = f.beacon.place;
        std::memcpy(g.pos, f.beacon.pos, sizeof(g.pos));
        all.push_back(std::move(g));
    }
    if (const f3net::LiveReport* r = dev_ && !debug_ && !together() ? desk_.report() : nullptr) {
        GameWorld::Friend g;
        g.id = kReportMark, g.name = "LIVE REPORT: " + r->name, g.space = r->space;
        std::memcpy(g.pos, r->pos, sizeof(g.pos));
        all.push_back(std::move(g));
    }
    std::vector<GameWorld::Friend> shown = all;
    for (int i = 0; i < kFriends; ++i) {
        if (!with[i]) continue;
        GameWorld::Friend g;
        g.id = uint32_t(1 + i), g.name = friendName(i), g.space = there[i].place, g.here = true;
        g.down = friendDown(i);
        g.pos[0] = there[i].eye[0], g.pos[1] = there[i].eye[1], g.pos[2] = there[i].feetZ;
        shown.push_back(std::move(g));
    }
    w->setFriends(shown);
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
                if (goUntil_ >= 0) break;  // se va a ella ahora mismo
                // Con el código de una campaña, también: en el Refugio aún no hay mapa con el que viajar
                if (goAtOnce && relay_.joined() && std::any_of(net_.found().begin(), net_.found().end(), [&](const Beacons::Found& f) { return f.id == e.id && f.beacon.campaign && f.at.relayed(); })) {
                    goUntil_ = now + kGoing, answered_ = e.name;
                    break;
                }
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
        if (auto o = was.find(g.id); o != was.end() && g.id != kReportMark && o->second != onMap_[g.id] && std::find(said.begin(), said.end(), g.id) == said.end())
            news = true, say(help_text::moved(g.name, onMap_[g.id]));
    for (auto it = onMap_.begin(); it != onMap_.end();)
        it = std::any_of(all.begin(), all.end(), [&](const GameWorld::Friend& g) { return g.id == it->first; }) ? std::next(it) : onMap_.erase(it);
    // Con el mapa abierto, las marcas se mueven cada segundo
    if (changed && (news || shown.size() != friends_ || (!shown.empty() && now - drawnAt_ > 1))) drawnAt_ = now, changed();
    friends_ = shown.size();
    goToBeacon(now);
}

}  // namespace f3
