// Lo de la campaña que pasa en el mundo (campaign.h). Quien habla, pulsa o elige en ese momento es el protagonista: el invitado lo
// pide, y lo hace la partida del anfitrión. Lo que esta pregunta sale en las gafas de todos, y vale lo primero que se conteste
#include "world/campaign.h"

#include <algorithm>
#include <cmath>

#include "net/party.h"
#include "world/game_world.h"
#include "world/help_signal.h"
#include "world/savegame.h"

namespace f3 {
using f3net::Party;
namespace {

constexpr uint32_t kCamp = fourcc("CAMP"), P = QuestRuntime::kPlayerRef;
constexpr float kQuestEvery = 0.5f;

template <class A>
void persistCampaign(A& a, Campaign& c) {
    uint32_t n = uint32_t(c.all.size());
    io(a, c.id, n);
    if constexpr (A::loading) c.all.assign(a.ok() ? std::min<size_t>(n, Campaign::kMost) : 0, {});
    for (Campaign::Member& m : c.all) io(a, m.id, m.owner, m.name, m.level, m.hero);
}

}  // namespace

Campaign readCampaign(const std::vector<uint8_t>& save) {
    std::vector<SaveSection> secs;
    Campaign c;
    if (unpackSave(save, secs))
        for (const SaveSection& s : secs)
            if (s.tag == kCamp) {
                SaveReader r(s.data, s.size);
                r.version = s.version;
                persistCampaign(r, c);
                if (!r.ok()) c = {};
            }
    return c;
}

std::vector<uint8_t> GameWorld::campaignBytes() {
    SaveWriter w;
    persistCampaign(w, campaign);
    return std::move(w.out);
}

std::vector<uint8_t> GameWorld::worldFor(const std::function<bool(const Campaign::Member&)>& may, const std::string& owner) {
    Campaign all;
    std::swap(all, campaign);
    if (may) {
        campaign.id = all.id;
        for (const Campaign::Member& m : all.all)
            if (may(m)) campaign.all.push_back(m);
        if (!owner.empty()) std::stable_partition(campaign.all.begin(), campaign.all.end(), [&](const Campaign::Member& m) { return m.owner == owner; });
    }
    std::vector<uint8_t> out = saveGame();
    std::swap(all, campaign);
    return out;
}

bool GameWorld::keepMember(uint32_t id, const std::string& owner, const std::vector<uint8_t>& hero) {
    const std::string name = onlineName(hero);
    if (!id || name.empty() || visiting_) return false;
    auto it = std::find_if(campaign.all.begin(), campaign.all.end(), [&](const Campaign::Member& m) { return m.id == id; });
    if (it == campaign.all.end()) {
        if (campaign.all.size() >= Campaign::kMost) return false;
        it = campaign.all.insert(it, Campaign::Member{});
        it->id = id;
    }
    if (!owner.empty()) it->owner = owner;
    it->name = name, it->level = std::max(1, onlineLevel(hero)), it->hero = hero;
    return true;
}

// ------------------------------------------------------------------ el invitado

bool GameWorld::partyUsable(uint32_t id) {
    const RefState* s = together && visiting_ && id != P ? ref(id) : nullptr;
    if (!s || !s->enabled || !here(*s) || s->trigger || s->inaccessible || s->parentOnly || !trade || trade->lookOnly()) return false;
    if (s->actor) return isDead(id) ? hasActivate(id) : !isCreature(id) && !hostile(id, P);
    if (s->baseType == fourcc("FURN") || s->baseType == fourcc("DOOR") || s->baseType == fourcc("TERM") || grabOnly(id)) return false;
    return hasActivate(id) || s->baseType == fourcc("TACT") || (s->baseType == fourcc("ACTI") && activateChildren_.count(id)) || (isLoose(id) && !mayLend(id));
}

bool GameWorld::partyAct(uint32_t id) {
    if (!partyUsable(id)) return false;
    trade->party({Party::What::kAct, id});
    return true;
}

bool GameWorld::partyDoor(uint32_t id) {
    if (!together || !visiting_ || !trade) return false;
    if (time_ - doorAsked_ > 3) doorAsked_ = time_, trade->party({Party::What::kDoor, id}), notify(help_text::kDoorAsked);
    return true;
}

void GameWorld::partyNews(const Party& p) {
    using W = Party::What;
    if (!visiting_ || !together) return;
    switch (p.what) {
        case W::kMenu: {
            f3net::PartyMenu m;
            if (!menuIn_.add(p, f3net::kMaxMenu) || !f3net::unpackMenu(menuIn_.bytes, m)) return;
            closeShared();
            shared_ = MessageBox{};
            shared_.kind = m.dialogue ? MessageBox::kDialogue : MessageBox::kMessage;
            shared_.title = m.title, shared_.text = m.text, shared_.buttons = m.buttons;
            sharedId_ = p.a;
            return;
        }
        case W::kMenuGone:
            if (p.a == sharedId_) closeShared(), sharedId_ = 0;
            return;
        case W::kQuest: {
            f3net::PartyQuest q;
            if (!f3net::unpackQuest(p.bytes, q) || !db_.quests.count(p.a)) return;
            rt_.mirror(p.a, q.running, q.completed, q.stage, {q.done.begin(), q.done.end()});
            const auto put = [&](std::set<std::pair<uint32_t, uint32_t>>& all, const std::vector<uint16_t>& now) {
                all.erase(all.lower_bound({p.a, 0}), all.upper_bound({p.a, 0xFFFFFFFFu}));
                for (uint16_t i : now) all.insert({p.a, i});
            };
            const auto was = objectivesShown_;
            put(objectivesShown_, q.shown), put(objectivesDone_, q.met);
            for (uint16_t i : q.shown)
                if (const QuestObjective* o = objective(p.a, i); o && !was.count({p.a, i}) && !objectivesDone_.count({p.a, i}) && !o->text.empty()) {
                    MessageBox m;
                    m.kind = MessageBox::kNotification, m.title = "Objective", m.text = textOf(o->text);
                    openMenu(m);
                }
            return;
        }
        case W::kXp:
            if (p.a) hooks_.actors->rewardXP(int(p.a));
            if (p.b) hooks_.actors->rewardKarma(int(int32_t(p.b)));
            return;
        case W::kNote: return hooks_.actors->addNote(p.a);
        case W::kShop:
            if (trade && ref(p.a)) trade->askShop(p.a);
            return;
        case W::kNo: return notify(p.a ? help_text::kDoorNo : help_text::kHostBusy);
        default: return;
    }
}

// Ya no vale: lo ha contestado otro
void GameWorld::closeShared() {
    if (!sharedOn_) return;
    sharedOn_ = false;
    menu_ = MessageBox{};
    menu_.kind = MessageBox::kNotification;
}

void GameWorld::tickShared() {
    if (!sharedId_ || sharedOn_ || sharedSeen_ == sharedId_ || menuOpen() || hookMenu_ || making_ >= 0 || !cellReady_) return;
    sharedSeen_ = sharedId_;
    openMenu(shared_);
    sharedOn_ = true;
}

bool GameWorld::pressShared(int index) {
    if (!sharedOn_) return false;
    closeShared();
    if (index >= 0 && trade) trade->party({Party::What::kPress, sharedId_, uint32_t(index)});
    return true;
}

// ------------------------------------------------------------------ el anfitrión

void GameWorld::partyAsks(int seat, const std::string& who, const Party& p) {
    using W = Party::What;
    if (visiting_ || !together || !trade) return;
    const auto no = [&](uint32_t why) { trade->party({W::kNo, why}); };
    if (p.what == W::kPress) {
        if (sharing() && p.a == menuId_ && p.b < menu_.buttons.size()) log("  campaña: elige " + who), talkSeat_ = seat, pressButton(int(p.b));
        return;
    }
    const RefState* s = ref(p.a);
    if (!s || !s->enabled || !here(*s) || s->inaccessible || s->parentOnly) return;
    if (p.what == W::kAct) {
        if (conversation_ && conversation_ == p.a && !menuOpen()) return void(skipDialogueLine());
        if (menuOpen() || hookMenu_ || conversation_ || !cellReady_ || s->baseType == fourcc("FURN") || s->baseType == fourcc("DOOR") || p.a == P) return no(0);
        log("  campaña: " + who + " activa " + name(p.a));
        talkSeat_ = seat;
        const bool plain = std::exchange(plainActivate_, true);
        activate(p.a);
        plainActivate_ = plain;
        if (!conversation_) talkSeat_ = -1;
        return;
    }
    if (p.what != W::kDoor || !s->teleport) return;
    const RefState* to = ref(s->teleport);
    const auto answer = [this, seat, door = p.a](int i) {
        if (i == 0) return void(useTeleportDoor(door));
        if (trade) trade->partyTo(seat, {W::kNo, 1});
    };
    if (!ask(help_text::doorAsk(who, to ? placeName(to->cell) : ""), {"Go", "Not now"}, answer)) no(0);
}

// Los vecinos de Tranquility Lane: los encargos de Betty son pegarles y matarlos, y entre todos los hace cualquiera. Ella no es de los suyos
bool GameWorld::guestTarget(uint32_t id) {
    if (!together || visiting_) return false;
    const Record* f = esm_.byEditorId("TranquilityLaneFaction");
    return f && factionRank(id, f->formId) >= 0;
}

// Un comerciante: la tienda, a quien le estaba hablando
bool GameWorld::shopForGuest(uint32_t merchant) {
    if (!together || visiting_ || !trade || talkSeat_ < 0) return false;
    trade->partyTo(talkSeat_, {Party::What::kShop, merchant});
    return true;
}

bool GameWorld::sharing() const {
    return !visiting_ && menuOpen() && !hookMenu_ && (menu_.kind == MessageBox::kDialogue || (menu_.kind == MessageBox::kMessage && menu_.id != kAsk));
}

f3net::PartyQuest GameWorld::questNow(uint32_t quest) const {
    f3net::PartyQuest q;
    std::set<uint16_t> done;
    rt_.look(quest, q.running, q.completed, q.stage, done);
    q.done.assign(done.begin(), done.end());
    const auto of = [&](const std::set<std::pair<uint32_t, uint32_t>>& all, std::vector<uint16_t>& out) {
        for (auto it = all.lower_bound({quest, 0}); it != all.end() && it->first == quest; ++it) out.push_back(uint16_t(it->second));
    };
    of(objectivesShown_, q.shown), of(objectivesDone_, q.met);
    return q;
}

void GameWorld::tellParty(float dt) {
    if (!together || visiting_ || !trade) {
        questTold_.clear(), menuTold_ = 0;
        return;
    }
    const uint32_t now = sharing() ? menuId_ : 0;
    if (now != menuTold_) {
        if (menuTold_) trade->partyAll({Party::What::kMenuGone, menuTold_});
        if (now) for (const Party& p : f3net::cut(Party::What::kMenu, now, f3net::packMenu({menu_.kind == MessageBox::kDialogue, menu_.title, menu_.text, menu_.buttons}))) trade->partyAll(p);
        menuTold_ = now;
    }
    if ((questLeft_ -= dt) > 0) return;
    questLeft_ = kQuestEvery;
    const bool first = questTold_.empty();  // con el mundo ya van todas como están
    for (const auto& [id, q] : db_.quests) {
        std::vector<uint8_t> bytes = f3net::packQuest(questNow(id));
        std::vector<uint8_t>& told = questTold_[id];
        if (bytes == told) continue;
        if (!first && !bytes.empty()) trade->partyAll({Party::What::kQuest, id, 0, 0, bytes});
        told = std::move(bytes);
    }
}

}  // namespace f3
