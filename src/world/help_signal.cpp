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
    cs.saves.toggleBeacon = [this] { toggle(); };
    cs.saves.searching = [this] { return net_.scanning(); };
    cs.saves.detectBeacons = [this] { detect(); };
    cs.saves.travelTo = [this](uint32_t id) { travelTo(id); };
    cs.saves.together = [this] { return visit_.together(); };
    cs.saves.goBack = [this] { goBack(); };
    cs.saves.shareMeta = [this] { shareMeta(); };
    cs.saves.metaShared = [this] { return metaSent_; };
    cs.saves.friendMeta = [this] { return friendMeta_.empty() ? std::pair<std::string, std::string>() : std::pair(help_text::onMeta(visit_.friendName()), friendMeta_); };
    cs.saves.voice = [this](std::string& who, std::string& theirs) {
        who = help_text::voiceOf(visit_.friendName()), theirs = visit_.friendVoice() == 1 ? "ON" : "OFF";
        return voice_;
    };
    cs.saves.toggleVoice = [this] { toggleVoice(); };
    cs.saves.mic = [this]() -> std::string { return !micOn_ ? "OFF" : mic_ == Mic::kDenied ? "NOT ALLOWED" : mic_ == Mic::kFailed ? "NOT AVAILABLE" : "ON"; };
    cs.saves.toggleMic = [this] { toggleMic(); };
    cs_ = &cs;
    net_.via(&relay_), visit_.via(&relay_);
    if (relay_.available()) {
        cs.saves.friendCode = [this] { return !relay_.hosting() ? "" : relay_.in() ? relay_.code() : std::string(help_text::kConnecting); };
        cs.saves.enterCode = [this] { enterCode(); };
    }
    if (relay_.available() && list_.available()) {
        cs.saves.friendCode = [this] {
            return !relay_.hosting() ? "" : !relay_.in() ? std::string(help_text::kConnecting) : public_ ? std::string(help_text::kPublic) : relay_.code();
        };
        cs.saves.togglePublic = [this] { togglePublic(); };
        cs.saves.lookPublic = [this] { lookPublic(); };
        cs.saves.publicBeacons = [this](std::string& note) {
            using S = f3net::PublicList::State;
            std::vector<CharacterSystem::SaveMenu::PublicRow> rows;
            for (const f3net::PublicBeacon& b : list_.all()) rows.push_back({b.name, (saved(b.contact) ? "FRIEND  " : "") + help_text::level(b.level), b.place});
            note = list_.state() == S::kLooking ? std::string(help_text::kSearching) + "..." : list_.state() == S::kFailed ? help_text::kPublicFailed : rows.empty() ? help_text::kPublicNone : "";
            return rows;
        };
        cs.saves.answerPublic = [this](int i) { answerPublic(size_t(i)); };
        // Al refrescar, A no debe pasar de responder una baliza a desbloquear a todos.
        cs.saves.blockedPlayers = [this] {
            return list_.state() == f3net::PublicList::State::kLooking ? 0 : int(blocked_.size());
        };
        cs.saves.unblockAll = [this] { unblockAll(); };
        cs.saves.stranger = [this] { return isStranger() ? visit_.friendName() : std::string(); };
        cs.saves.mayTake = [this] { return !visit_.items().asksFirst(); };
        cs.saves.allowItems = [this](bool yes) { allowItems(yes); };
        cs.saves.friendAction = [this]() -> std::string {
            const auto& who = relay_.friendWho();
            if (file_.empty() || !visit_.link().friendRelayed() || who.empty() || !relay_.friendHere()) return {};
            return (saved(who) ? "REMOVE FRIEND " : "ADD FRIEND ") + visit_.friendName();
        };
        cs.saves.toggleFriend = [this] {
            if (visit_.together() && visit_.link().friendRelayed() && relay_.friendHere())
                changeFriend(relay_.friendWho(), visit_.plainName());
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
        cs.saves.blockStranger = [this] { block(); };
    }
    if (relay_.available() && desk_.available()) {
        cs.saves.liveReport = [this] { return liveReport(); };
        cs.saves.toggleLiveReport = [this] { toggleLiveReport(); };
        cs.saves.debugVisit = [this] { return debugVisit(); };
    }
    visit_.tell = [this](FriendVisit::News n, const std::string& why) { news(n, why); };
    visit_.items().tell = [this](const std::string& s) { say(s); };
    visit_.items().wants = [this] {
        if (now_ - wantedAt_ < 60) return;
        wantedAt_ = now_;
        say(help_text::wants(visit_.friendName()));
    };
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
    if (dev_ || !desk_.available() || !relay_.available() || (visit_.busy() && !net_.raised()) || !world_) return 0;
    desk_.ask(now_, relay_.key());
    if (desk_.status() == f3net::Desk::Status::kClosed) return 0;
    return std::any_of(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == desk_.devWho(); }) ? 0 : 1;
}

void HelpSignal::toggleLiveReport() {
    using S = f3net::Desk::Status;
    if (reporting_) return endReport(help_text::kLiveCancelled);
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);
    if (visit_.together() || visit_.calling()) return say(help_text::kNotNow);
    if (desk_.status() == S::kBusy) return desk_.askAgain(), say(help_text::kLiveBusy);
    if (desk_.status() == S::kClosed) return say(help_text::kLiveClosed);
    // Lo mismo que mira el servidor, para no pedirle permiso y luego decir que no
    const std::string ours = f3net::publicList(data_), &his = desk_.list();
    if (ours != his) return say(ours.substr(ours.find('-') + 1) != his.substr(his.find('-') + 1) ? help_text::kLiveVersion : help_text::kLiveData);
    wantReport_ = true, wantUntil_ = now_ + kGoing;
}

void HelpSignal::launchReport() {
    f3net::Beacon b;
    if (reporting_ || visit_.together() || visit_.calling() || !world_ || !mine(*world_, b)) return say(help_text::kNotNow);
    if (net_.raised()) send(false);  // la de ayuda y esta no van a la vez
    if (relay_.active()) relay_.leave();
    if (!net_.raise(b, true)) return say(help_text::kLiveOffline);
    visit_.openDoor(b.name);
    public_ = stranger_ = devCame_ = logSent_ = false, reporting_ = true, allowed_.clear();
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
    if (visit_.together() || visit_.calling()) return say(help_text::kNotNow);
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
        desk_.serve(now, serveOn_ && playing_ && (debug_ || (!visit_.together() && !visit_.calling())), f3net::publicList(data_), relay_.devKey());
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
    out.place = w.playerSpace(out.pos);
    out.data = data_;
    out.door = w.inCharGen() ? uint16_t(0) : visit_.door();
    return !out.name.empty() && out.place && !w.visiting();
}

void HelpSignal::toggle() { send(false); }
void HelpSignal::togglePublic() { send(true); }

void HelpSignal::send(bool open) {
    if (net_.raised()) {
        public_ = false;
        visit_.closeDoor();
        net_.lower();
        if (relay_.hosting()) relay_.leave();
        if (std::exchange(reporting_, false)) visit_.lookOnly(false);
        say(help_text::kTakenBack);
        return;
    }
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);  // aún sin nombre (el nacimiento)
    const bool ok = net_.raise(b);
    if (ok) {
        visit_.openDoor(b.name);
        mine(*world_, b);  // ya con la puerta abierta
        public_ = open, stranger_ = unlisted_ = false, idleAt_ = now_, allowed_.clear();
        visit_.items().askFirst(open);
        relay_.publish(open ? card(*world_, b) : "");
        if (!relay_.hosting() || open) net_.forgetOnline(), relay_.host();
    }
    say(!ok ? help_text::kNoNetwork : open ? help_text::kPublicSent : help_text::kSent);
}

void HelpSignal::enterCode() {
    if (!askCode) return;
    if (!world_ || f3net::cleanName(world_->playerName()).empty()) return say(help_text::kNotYet);
    askCode([this](const std::string& typed) { joinCode(typed); });
}

void HelpSignal::joinCode(const std::string& typed) {
    if (visit_.together() || visit_.calling()) return say(help_text::kNotNow);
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
    if (visit_.together() || visit_.calling()) return say(help_text::kNotNow);
    if (!world_ || f3net::cleanName(world_->playerName()).empty()) return say(help_text::kNotYet);
    // Si no va a poder ir, que no ocupe el sitio de otro
    if (std::string why; goAtOnce && !world_->canVisit(&why)) return say(why);
    stranger_ = true, answered_ = b.name;
    join(b.code);
    if (!relay_.joined()) return;
    say(help_text::answering(b.name));
    if (goAtOnce) goUntil_ = now_ + kGoing;
}

// Líneas, como las quiere servidor/salas.js
std::string HelpSignal::card(GameWorld& w, const f3net::Beacon& b) const {
    std::string s = f3net::publicList(data_) + "\n" + b.name + "\n" + std::to_string(cs_ ? cs_->level(CharacterSystem::kPlayerRef) : 1) + "\n" +
                    f3net::cleanName(w.placeName(w.playerCellId())) + "\n" + (b.door ? "0" : "1");
    for (const auto& [who, name] : blocked_) s += "\n" + who;
    for (const auto& entry : contacts_) s += "\n+" + entry.first;
    return s;
}

void HelpSignal::allowItems(bool yes) {
    visit_.items().askFirst(!yes);
    allowed_ = yes ? relay_.friendWho() : "";
    say(help_text::allowed(visit_.friendName(), yes));
}

void HelpSignal::block() {
    const std::string who = visit_.link().friendRelayed() ? relay_.friendWho() : "", name = visit_.plainName();
    if (!isStranger()) return;
    if (!who.empty()) {
        blocked_.erase(std::remove_if(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == who; }), blocked_.end());
        if (blocked_.size() >= kMostBlocked) blocked_.erase(blocked_.begin());
        contacts_.erase(who), metas_.erase(who);
        blocked_.push_back({who, name});
        write();
    }
    goBack();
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
        if (!friendMeta_.empty() && who == relay_.friendWho()) metas_[who] = friendMeta_;
        say("Saved " + name + ". Add each other to highlight public beacons.");
    }
    write();
}

void HelpSignal::shareMeta() {
    if (!visit_.together()) return;
    auto send = [this] {
        if (!visit_.together()) return;  // se ha ido mientras se escribía
        visit_.sendMeta(meta_);
        metaSent_ = true;
        say(help_text::metaSent(visit_.friendName(), meta_));
    };
    if (!meta_.empty() && !metaSent_) return send();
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
    if (!visit_.together()) metaSent_ = false, friendMeta_.clear();
    if (!visit_.busy()) metaIn_.clear();
    if (const std::string got = visit_.takeMeta(); !got.empty()) metaIn_ = got;
    if (!visit_.together() || metaIn_.empty()) return;
    const std::string name = std::exchange(metaIn_, {});
    if (name == friendMeta_) return;
    friendMeta_ = name;
    const std::string& who = relay_.friendWho();
    if (visit_.link().friendRelayed() && saved(who)) metas_[who] = name, write();
    if (now_ - metaAt_ < 5) return;  // que no pueda llenar la vista de avisos
    metaAt_ = now_;
    say(help_text::metaOf(visit_.friendName(), name));
}

float voiceGain(const float from[3], const float at[3]) {
    const float d = std::hypot(from[0] - at[0], from[1] - at[1], from[2] - at[2]);
    return 1.4f * std::clamp(1.0f - (d - 350) / 4000, 0.5f, 1.0f);
}

void HelpSignal::toggleVoice() {
    if (!visit_.together()) return;
    voice_ = !voice_, micOn_ = true;
    micSaid_ = Mic::kOff;
    if (!withStranger()) voiceKept_ = voice_, write();
    visit_.sendVoiceOn(voice_);
    if (!voice_) return;
    const std::string& who = visit_.friendName();
    if (visit_.friendVoice() < 0) return say(help_text::voiceOld(who));
    if (!visit_.friendVoice()) say(help_text::voiceWaiting(who));
}

void HelpSignal::updateVoice(double now) {
    const uint32_t with = visit_.together() ? visit_.link().friendId() : 0;
    if (with != voiceWith_) {                     // ha llegado, se ha ido, o ha vuelto a entrar
        if (with) voice_ = (voiceKept_ && !withStranger()) || debugVisitor(), micOn_ = true, visit_.sendVoiceOn(voice_);
        voiceWith_ = with, voiceAt_ = now, heardVoice_ = -1, micSaid_ = Mic::kOff;
        if (!with) voice_ = false;
        sender_.reset(), player_->reset();
    }
    // Se dice al empezar y al acabar; quien lo pide sin que se le haya abierto, como mucho cada minuto
    if (const int theirs = with ? visit_.friendVoice() : -1; theirs != heardVoice_) {
        const bool had = heardVoice_ == 1;
        heardVoice_ = theirs;
        if (theirs == 1 && !voice_ && now - voiceSaid_ > 60) voiceSaid_ = now, say(help_text::voiceAsks(visit_.friendName()));
        if (theirs == 0 && had && voice_) say(help_text::voiceOff(visit_.friendName()));
    }
    const bool linked = with && voiceLinked();
    if (linked != linked_) {
        linked_ = linked, sender_.reset(), player_->reset();
        if (linked) say(help_text::voiceBoth(visit_.friendName()));
        if (log) log(linked ? "voz: abierta" : "voz: cerrada");
    }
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
        for (std::vector<f3net::VoiceFrame> f; linked && !(f = sender_.take()).empty();) visit_.sendVoice(f);
    }
    for (const f3net::VoiceFrame& f : visit_.takeVoice())
        if (linked) player_->push(f);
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
    relay_.log = log;
    if (relay_.hosting() && !net_.raised() && !visit_.guestHere()) relay_.leave();
    if (relay_.joined()) {  // mientras se siga su baliza, o se esté allí
        const auto& f = net_.found();
        if (!relay_.in() || net_.scanning() || visit_.busy() || std::any_of(f.begin(), f.end(), [](const Beacons::Found& o) { return o.at.relayed(); })) usedAt_ = now;
        if (now - usedAt_ > 5) relay_.leave();
        // Tampoco se va con quien se ha bloqueado
        if (std::any_of(blocked_.begin(), blocked_.end(), [&](const auto& b) { return b.first == relay_.friendWho(); })) {
            relay_.leave(), net_.forgetOnline();
            say(help_text::kPublicGone);
        }
    }
    // Quien entra en una sala pública y no viene ocupa el sitio de otro
    if (!public_ || !relay_.hosting() || !relay_.friendHere() || visit_.guestHere()) idleAt_ = now;
    if (now - idleAt_ > kIdler) idleAt_ = now, relay_.host();
    relay_.allowDirect(relay_.hosting() ? (!public_ && !reporting_) || visit_.guestHere() : !stranger_ || visit_.away());
    relay_.update(now);
    visit_.friendIsDev(relay_.friendDev() && (!visit_.link().friendId() || visit_.link().friendRelayed()));
    // El servidor puede anunciar un cambio de visitante en este mismo fotograma.
    // Revisar el permiso antes de entregar las peticiones de objetos a la visita.
    if (public_ && relay_.hosting() && relay_.friendWho() != allowed_) visit_.items().askFirst(true);
    if (list_.update(now)) {
        if (relay_.hosting()) list_.forget(relay_.code());
        list_.friendsFirst([this](const std::string& who) { return saved(who); });
        if (cs_) cs_->menus().publicChanged();
    }
    for (const f3net::Relay::Event e : relay_.takeEvents()) {
        using E = f3net::Relay::Event;
        const bool host = relay_.hosting();
        switch (e) {
            case E::kIn:
                if (host && reporting_) break;
                if (host) say(public_ ? std::string(help_text::kPublicOn) : help_text::code(relay_.code()));
                else usedAt_ = now, net_.scan(now);
                break;
            case E::kNoServer:
                if (reporting_) endReport(help_text::kLiveOffline);
                else say(host ? help_text::kNoServer : help_text::kNoInternet);
                break;
            case E::kNobody: say(debug_ ? std::string(help_text::kReportGone) : stranger_ ? std::string(help_text::kPublicGone) : help_text::nobody(typed_)); break;
            case E::kFull: say(stranger_ ? help_text::full(answered_) : help_text::codeFull()); break;
            case E::kHere: {
                const std::string& who = relay_.friendWho();
                // Quien vuelve de un corte no es otra visita
                if (visit_.guestHere() || (who == toldWho_ && now - toldAt_ < 60)) break;
                toldWho_ = who, toldAt_ = now;
                if (log) log("baliza: alguien responde");
                if (world_) world_->radioSignal(true);
                const auto c = contacts_.find(who);
                say(reporting_ ? std::string(help_text::kLiveComing) : help_text::coming(c == contacts_.end() ? (relay_.friendDev() ? "The Port Dev" : "") : c->second));
                break;
            }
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

bool HelpSignal::travelTo(uint32_t id) {
    if (id == kReportMark) return goToReport(), debug_;
    auto no = [&](const std::string& s) { return say(s), false; };
    if (!world_ || visit_.away() || visit_.calling()) return false;
    if (visit_.guestHere()) return no(help_text::kNotNow);  // con un invitado no se le deja solo
    std::string why;
    if (!world_->canVisit(&why)) return no(why);
    for (const Beacons::Found& f : net_.found()) {
        if (f.id != id) continue;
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

void HelpSignal::leaveFor(uint32_t id, const std::string& name, bool own) {
    std::string why;
    if (!world_ || (visit_.busy() && !visit_.door())) return say(help_text::kNotNow);
    if (!world_->canVisit(&why)) return say(why);
    for (const Beacons::Found& f : net_.found()) {
        if (f.id != id) continue;
        if (!f.beacon.door) return say(help_text::closed(name));
        std::string me = own || !visit_.hero ? std::string() : f3net::cleanName(GameWorld::onlineName(visit_.hero()));
        if (me.empty()) me = f3net::cleanName(world_->playerName());
        visit_.closeDoor(), net_.lower();  // quien va a ayudar no pide ayuda
        say(help_text::traveling(name));
        return visit_.travel(name, {f.at.ip, f.beacon.door}, me, own, debug_);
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
    if (!visit_.guestHere()) return;
    if (reporting_) return endReport(help_text::kLiveOver);
    const std::string who = visit_.friendName();
    visit_.closeDoor();
    net_.lower();
    say(help_text::left(who));
}

void HelpSignal::news(FriendVisit::News n, const std::string& why) {
    using N = FriendVisit::News;
    const std::string& who = visit_.friendName();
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
            if (world_ && world_->makingHero()) say(help_text::kMakeHero);
            return;
        case N::kBack: return say(help_text::kHome);
        case N::kEnded: return say(help_text::ended(who));
        case N::kLostHost: return say(help_text::cut(who));
        case N::kGuestHere:
            if (reporting_) return devCame_ = true, say(help_text::liveHere(who));
            return say(help_text::here(who));
        case N::kGuestLeft: {  // ya ha ayudado. En un corte la baliza sigue, para que pueda volver
            if (reporting_) return endReport(help_text::kLiveOver);
            const std::string name = who;
            visit_.closeDoor();
            net_.lower();
            return say(help_text::left(name));
        }
        case N::kGuestLost: return say(help_text::dropped(who));
        case N::kFell: return say(help_text::kFell);
        case N::kGuestFell: return say(help_text::fell(who));  // la baliza sigue: puede volver
    }
}

// Cada uno le dice al otro cómo es, al encontrarse y cuando cambia de ropa, de arma o de cara
void HelpSignal::updateLook(double now) {
    if (!visit_.together()) {
        look_ = {}, lookNumber_ = 0, toldLook_.clear(), lookAt_ = -100;
        return;
    }
    if (const auto bytes = visit_.takeLook(); !bytes.empty())
        if (f3net::Look l; f3net::unpackLook(bytes, l)) {
            look_ = std::move(l), lookNumber_ = ++looks_;
            visit_.callFriend(look_.name);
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
    auto bytes = f3net::packLook(l);
    if (bytes == toldLook_) return;
    visit_.sendLook(bytes);
    toldLook_ = std::move(bytes);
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
    net_.log = visit_.log = log;
    updateOnline(now);
    updateReports(now);
    askWho(now);
    visit_.update(now, w, ready, mine_);
    updateMeta();
    updateLook(now);
    updateVoice(now);
    f3net::Beacon b;
    if (w && net_.raised() && mine(*w, b)) {
        net_.move(b);
        if (public_ && relay_.hosting() && now - cardAt_ > 1) cardAt_ = now, relay_.publish(card(*w, b));
    }
    net_.update(now);
    relay_.flush(now);

    if (!w) return;  // lo que haya pasado se dice cuando vuelva a haber partida
    f3net::Pose there;
    const bool with = visit_.friendPlace(there);
    std::vector<GameWorld::Friend> all;
    for (const Beacons::Found& f : net_.found()) {
        if (with && f.beacon.name == visit_.friendName()) continue;  // ya se le ve a él
        GameWorld::Friend g;
        g.id = f.id, g.name = f.beacon.name, g.space = f.beacon.place;
        std::memcpy(g.pos, f.beacon.pos, sizeof(g.pos));
        all.push_back(std::move(g));
    }
    if (const f3net::LiveReport* r = dev_ && !debug_ && !with ? desk_.report() : nullptr) {
        GameWorld::Friend g;
        g.id = kReportMark, g.name = "LIVE REPORT: " + r->name, g.space = r->space;
        std::memcpy(g.pos, r->pos, sizeof(g.pos));
        all.push_back(std::move(g));
    }
    std::vector<GameWorld::Friend> shown = all;
    if (with) {
        GameWorld::Friend g;
        g.id = 1, g.name = visit_.friendName(), g.space = there.place, g.here = true;
        g.pos[0] = there.eye[0], g.pos[1] = there.eye[1], g.pos[2] = there.feetZ;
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
