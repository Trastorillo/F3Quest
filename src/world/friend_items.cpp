#include "world/friend_items.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/own_records.h"
#include "net/party.h"
#include "script/bytecode.h"
#include "world/game_world.h"
#include "world/esm_text.h"
#include "world/help_signal.h"
#include "world/inventory.h"

namespace f3 {
using f3net::Goods;
namespace {

constexpr uint32_t P = QuestRuntime::kPlayerRef;
constexpr uint32_t kCaps = 0xF;
constexpr uint16_t kShowBarterMenu = 0x1173;
constexpr uint32_t kPlaced = 0xFF000000;  // desde aquí, lo que se ha puesto en la partida, que no es de nadie

// Sin guiones ni listas: el montón se queda con el mejor estado de los dos, como al pasarlo de un contenedor a otro
void put(ActorHooks& a, uint32_t who, const Goods& g, bool silent) {
    const bool had = a.itemCount(who, g.form) > 0;
    const float was = had ? a.itemCondition(who, g.form) : 0;
    a.addItem(who, g.form, g.count, silent);
    a.setItemCondition(who, g.form, std::max(was, g.condition));
}

}  // namespace

void FriendItems::toast(bool drunk) {
    if (side_ != kGuest || lookOnly_) return;
    f3net::SceneNews n;
    n.what = f3net::SceneNews::What::kToast, n.value = drunk;
    out_.push_back(f3net::packScene(n));
}

void FriendItems::party(const f3net::Party& p) {
    if (side_ != kNobody && !lookOnly_) out_.push_back(f3net::packParty(p));
}

void FriendItems::use(const f3net::Use& u) {
    if (side_ == kNobody) return;
    if (side_ == kGuest && lookOnly_) {
        if (tell) tell(help_text::kLookOnly);
        return;
    }
    if (u.what == f3net::Use::What::kUnlocked) changed_ = true;  // la ganzúa y la experiencia
    out_.push_back(f3net::packUse(u));
}

// ------------------------------------------------------------------ en el mundo

bool GameWorld::lendable(uint32_t form) { return !x_.questItems.count(form) && !missionThing(form) && hooks_.actors->canLend(form); }

// Las cosas sin marcar que son de una misión llevan su nombre delante (MQ04Undies), y los guiones las buscan en el anfitrión
bool GameWorld::missionThing(uint32_t form) {
    const Record* r = esm_.byFormId(form);
    if (!r || r->type != fourcc("MISC")) return false;
    const std::string id = esm_.editorId(*r);
    return std::any_of(db_.quests.begin(), db_.quests.end(), [&](const auto& q) {
        const std::string& e = q.second.edid;
        return e.size() >= 4 && id.compare(0, e.size(), e) == 0;
    });
}

GameWorld::Lend GameWorld::lendKind(uint32_t id) {
    RefState* s = ref(id);
    if (s && s->actor && id != P && !isDead(id)) return sells(id) ? Lend::kShop : Lend::kNothing;
    if (!s || !s->enabled || id == P || s->trigger || s->inaccessible || s->parentOnly || hasActivate(id) || activateChildren_.count(id)) return Lend::kNothing;
    if (s->actor) return isDead(id) ? Lend::kBox : Lend::kNothing;
    return isLoose(id) ? Lend::kLoose : isContainer(id) ? Lend::kBox : Lend::kNothing;
}

bool GameWorld::mayLend(uint32_t id) {
    RefState* s = ref(id);
    if (!s || lendKind(id) != Lend::kLoose || !lendable(isMine(id) ? mineItem(s->base) : s->base)) return false;
    // Los que tienen nombre propio en los datos los busca algún guion
    const Record* r = s->placed ? nullptr : esm_.byFormId(id);
    return !r || esm_.editorId(*r).empty();
}

// Las tiendas no están marcadas en los datos: la abre el guion de una frase (ShowBarterMenu), con sus condiciones de sitio, hora y
// misión. Quien pueda decir una ahora, comercia. En las gafas se pregunta en cada fotograma: de visita vale un rato
bool GameWorld::sells(uint32_t id) {
    const RefState* s = ref(id);
    if (!s || !s->actor || !s->enabled || id == P || !here(*s) || isDead(id) || hooks_.combat->isInCombat(id) || hooks_.combat->knockedState(id)) return false;
    if (!shopLinesRead_) {
        shopLinesRead_ = true;
        for (const auto& [form, in] : db_.infos) {
            bool opens = false;
            for (const ScriptCode* sc : {&in.beginScript, &in.endScript})
                if (!sc->empty()) forEachCall(sc->code, [&](const CallSite& c) { opens = opens || c.op == kShowBarterMenu; });
            if (opens) shopLines_.push_back(form);
        }
        std::sort(shopLines_.begin(), shopLines_.end());
    }
    if (visiting_)
        if (const auto it = sellsSeen_.find(id); it != sellsSeen_.end() && time_ < it->second.first && time_ > it->second.first - 2) return it->second.second;
    const bool yes = std::any_of(shopLines_.begin(), shopLines_.end(), [&](uint32_t f) {
        const auto in = db_.infos.find(f);
        return in != db_.infos.end() && infoUsable(in->second, id, P);
    });
    if (visiting_) sellsSeen_[id] = {time_ + 1, yes};
    return yes;
}

void GameWorld::openShop(uint32_t id) {
    if (!menuOpen() && !hookMenu_) openHookMenu(GameMenu::kBarter, int(id), refName(id), "");
}

bool GameWorld::dealWithFriend(uint32_t merchant, const Lot& buys, const Lot& sells, int total) {
    if (!visiting_) return false;
    if (!trade) return true;
    const auto mine = [&](const Lot& l) { return std::all_of(l.begin(), l.end(), [&](const auto& i) { return lendable(i.first); }); };
    if (!mine(buys)) trade->refuse(false);
    else if (!mine(sells)) trade->refuse(true);
    else trade->barter(merchant, buys, sells, total);
    return true;
}

bool GameWorld::boxLocked(uint32_t id) {
    RefState* s = ref(lockRef(id));
    return s && s->locked;
}

std::vector<uint32_t> GameWorld::visitUsables() {
    std::vector<uint32_t> out;
    for (uint32_t id : hereRefs_)
        if (const RefState* s = ref(id); s && s->enabled && here(*s) && (visitTerminal(id) || lendKind(id) != Lend::kNothing || partyUsable(id))) out.push_back(id);
    return out;
}

void GameWorld::visitDoorState(uint32_t id, bool open) {
    if (!visiting_) return;
    RefState* s = ref(id);
    if (!s || s->teleport || s->baseType != fourcc("DOOR")) return;
    // El visitante puede haber movido la hoja solo en la vista. Reconciliarla incluso si el dato ya coincide.
    s->open = open;
    if (waits_.ref == id) waits_ = {};
    if (here(*s)) view_.setOpenState(id, open, false);
}

// ---- Lo que dicen los personajes del anfitrión, a él o entre ellos: el invitado lo oye donde lo dicen y lee el subtítulo. Solo
// viaja qué frase es. Las respuestas y los menús siguen siendo del anfitrión.
void GameWorld::tellLine(const Talk& t, const SpeechLine& l, uint32_t voice) {
    if (!trade || visiting_ || t.speaker == voiceRef_) return;  // una holocinta es del Pip-Boy de cada uno
    f3net::SceneNews n;
    n.what = f3net::SceneNews::What::kSay, n.ref = t.speaker, n.value = t.info, n.place = spaceOf(player());
    std::memcpy(n.pos, l.pos, sizeof(n.pos));
    n.voice = voice, n.listener = t.target, n.line = uint8_t(t.response), n.talk = l.conversation;
    trade->said(n);
}

void GameWorld::tellHush(uint32_t speaker) {
    if (!trade || visiting_ || speaker == voiceRef_) return;
    f3net::SceneNews n;
    n.what = f3net::SceneNews::What::kHush, n.ref = speaker;
    trade->said(n);
}

void GameWorld::friendSays(const f3net::SceneNews& n) {
    friendHushes(n.ref, true);  // dice una cada vez: tras un corte de la red llegan juntas, y vale la última
    const auto in = db_.infos.find(n.value);
    if (in == db_.infos.end() || n.line >= in->second.responses.size() || n.ref == P) return;
    if (!cellReady_ || n.place != spaceOf(player())) return;  // aún no ha llegado donde está el anfitrión
    const Response& r = in->second.responses[n.line];
    const RefState* s = ref(n.ref);
    SpeechLine l;
    l.speaker = n.ref, l.target = n.listener, l.info = n.value, l.response = n.line, l.conversation = n.talk;
    std::memcpy(l.pos, n.pos, sizeof(l.pos));
    if (s) l.speakerName = refName(n.ref);
    const float* me = player().pos;
    if (std::hypot(std::hypot(me[0] - n.pos[0], me[1] - n.pos[1]), me[2] - n.pos[2]) < kVoiceReach)
        l.text = gameTextToUtf8(reinterpret_cast<const uint8_t*>(r.text.data()), r.text.size());
    if (isWandererLine(n.value)) l.text = wandererText(l.text, wandererState()), l.silent = true;
    const Record* type = n.voice ? esm_.byFormId(n.voice) : nullptr;
    voicePath(l, type && type->type == fourcc("VTYP") ? n.voice : 0, r.number ? r.number : n.line + 1);
    const float d = view_.speak(l);
    FriendLine& now = friendLines_[n.ref];
    now.suffix = l.voiceSuffix;
    now.until = time_ + (d > 0 ? d : std::max(2.0f, float(r.text.size()) * 0.07f)) + 0.4;
    if (r.speakerIdle && s && here(*s)) gesture(n.ref, name(r.speakerIdle)), speechIdles_.insert(n.ref);
    if (const RefState* o = ref(n.listener); r.listenerIdle && o && here(*o) && n.listener != P)
        gesture(n.listener, name(r.listenerIdle)), speechIdles_.insert(n.listener), now.listener = n.listener;
}

void GameWorld::friendHushes(uint32_t speaker, bool voice) {
    const auto it = friendLines_.find(speaker);
    if (it == friendLines_.end()) return;
    const FriendLine was = it->second;
    friendLines_.erase(it);
    if (voice) {
        SpeechLine l;
        l.speaker = speaker, l.voiceSuffix = was.suffix;
        view_.hush(l);
    }
    for (uint32_t who : {speaker, was.listener})
        if (who && speechIdles_.erase(who)) gesture(who, "");
}

void GameWorld::friendSilence() {
    while (!friendLines_.empty()) friendHushes(friendLines_.begin()->first, true);
}

void GameWorld::visitScene(const f3net::SceneNews& n) {
    using W = f3net::SceneNews::What;
    if (!visiting_) return;
    if (n.what == W::kRuin) {
        x_.lodApocalypse = true;
        return view_.lodApocalypse();
    }
    if (n.what == W::kWhale) return whaleComes(n, false);
    if (n.what == W::kSay) return friendSays(n);
    if (n.what == W::kHush) return friendHushes(n.ref, true);
    RefState* s = n.ref == P ? nullptr : ref(n.ref);
    // Lo ha puesto un guion después de llegar el invitado
    if (const Record *c = esm_.byFormId(n.place), *b = esm_.byFormId(n.value); !s && n.what == W::kMove && n.ref >= kPlaced && b && c && c->type == fourcc("CELL")) {
        if (ItemDb::isItemType(b->type) || b->type == fourcc("NPC_") || b->type == fourcc("CREA")) return;  // llegan por otro lado
        notRefs_.erase(n.ref);
        RefState fresh;
        fresh.ref = n.ref, fresh.base = n.value, fresh.placed = true;
        setCell(fresh, n.place);
        std::memcpy(fresh.pos, n.pos, sizeof(fresh.pos)), std::memcpy(fresh.rot, n.rot, sizeof(fresh.rot));
        fillBase(fresh);
        const RefState& r = refs_.emplace(n.ref, std::move(fresh)).first->second;
        if (here(r)) addHere(r.ref), view_.placed(r.ref, r.base, r.pos, r.rot);
        return;
    }
    if (!s || s->actor) return;  // los personajes van por otro lado (applyActors)
    switch (n.what) {
        case W::kAnim:
            animGroups_[n.ref] = {int(n.value), time_};
            log("  visita: se mueve " + name(n.ref));
            if (here(*s)) showGroup(n.ref);
            return;
        case W::kShow:
            s->selfEnabled = n.value != 0;
            refreshEnabled(n.ref);
            if (s = ref(n.ref); s && s->enabled != (n.value != 0)) s->enableParent = 0, refreshEnabled(n.ref);
            return;
        case W::kMove: {
            const Record* c = esm_.byFormId(n.place);
            if (!c || c->type != fourcc("CELL")) return;
            const bool was = here(*s);
            std::memcpy(s->pos, n.pos, sizeof(s->pos)), std::memcpy(s->rot, n.rot, sizeof(s->rot));
            setCell(*s, n.place);
            if (here(*s) && was) view_.moveRef(n.ref, s->pos, s->rot);
            else if (here(*s)) addHere(n.ref), syncView({n.ref});
            else if (was) hideAway(n.ref);
            return;
        }
        case W::kBreak: {
            const Destruction& d = destruction(s->base);
            if (d.health <= 0) return;
            const float left = std::clamp(n.pos[0], 0.0f, d.health);
            x_.objectHealth[n.ref] = left;
            if (left <= 0) x_.destroyed.insert(n.ref);
            const int at = d.stageAt(left), look = d.lookAt(left);
            if (!here(*s)) return;
            if (at >= 0) hooks_.combat->objectStage(n.ref, s->pos, d.stages[size_t(at)].number, 0, 0);
            if (look) view_.setLook(n.ref, look, 0);
            return;
        }
        case W::kSound:
            if (const Record* r = esm_.byFormId(n.value); r && r->type == fourcc("SOUN") && here(*s)) view_.playSound(n.value, s->pos);
            return;
        default: return;
    }
}

std::string GameWorld::refText(uint32_t id) {
    const RefState* s = ref(id);
    char t[640];
    if (!s) return std::snprintf(t, sizeof t, "%08X does not exist", unsigned(id)), t;
    int n = std::snprintf(t, sizeof t, "ref %08X base %08X cell %08X world %08X pos %.1f %.1f %.1f rot %.3f %.3f %.3f enabled %d self %d open %d locked %d",
        unsigned(id), unsigned(s->base), unsigned(s->cell), unsigned(s->world), double(s->pos[0]), double(s->pos[1]), double(s->pos[2]),
        double(s->rot[0]), double(s->rot[1]), double(s->rot[2]), s->enabled, s->selfEnabled, s->open, s->locked);
    std::string out(t, size_t(std::max(0, n)));
    if (const auto a = animGroups_.find(id); a != animGroups_.end()) out += " anim " + std::to_string(a->second.first);
    if (const auto h = x_.objectHealth.find(id); h != x_.objectHealth.end()) out += " objectHealth " + std::to_string(h->second);
    if (x_.destroyed.count(id)) out += " destroyed";
    if (s->placed) out += " placed";
    if (s->actor) {
        n = std::snprintf(t, sizeof t, " health %.0f dead %d package %08X sitting %08X", hooks_.actors->getAV(id, 16), isDead(id), unsigned(s->current), unsigned(s->sittingOn));
        out.append(t, size_t(std::max(0, n)));
    }
    return out;
}

bool GameWorld::visitActivate(uint32_t id) {
    if (visitUse(id) || partyAct(id)) return true;
    const Lend k = lendKind(id);
    if (!trade || k == Lend::kNothing) return true;  // no pasa nada: el mundo es de otro
    if (k == Lend::kShop) trade->askShop(id);
    else if (k == Lend::kLoose && !mayLend(id)) trade->refuse(false);
    else trade->ask(id, k == Lend::kBox);
    return true;
}

bool GameWorld::lying(uint32_t id, uint32_t& form, int& count, float& condition) {
    RefState* s = ref(id);
    if (!s || !s->enabled || !isLoose(id)) return false;
    if (isMine(id)) {
        form = mineItem(s->base), count = 1, condition = 1;
        return true;
    }
    form = s->base;
    // Lo que hay por el mundo está gastado; lo que ha soltado el jugador, como lo dejó
    count = std::max(1, int(s->count)), condition = 0.4f + 0.5f * float((id * 2654435761u) >> 16) / 65535.0f;
    if (const auto it = x_.dropped.find(id); it != x_.dropped.end()) count = std::max(1, it->second.first), condition = it->second.second;
    return true;
}

void GameWorld::liftUp(uint32_t id) {
    x_.dropped.erase(id);
    setEnabled(id, false);
}

void GameWorld::putBack(uint32_t id, int count, float condition) {
    if (!ref(id)) return;
    x_.dropped[id] = {count, condition};
    setEnabled(id, true);
}

uint32_t GameWorld::putDown(uint32_t id, uint32_t form, int count, float condition, uint32_t cell, const float pos[3]) {
    const Record *c = esm_.byFormId(cell), *b = esm_.byFormId(form);
    if (!c || c->type != fourcc("CELL") || !b || !ItemDb::isItemType(b->type) || (id && refs_.count(id))) return 0;
    RefState s;
    s.ref = id ? id : nextPlaced_++;
    s.base = form;
    s.placed = true;
    setCell(s, cell);
    std::memcpy(s.pos, pos, sizeof(s.pos));
    fillBase(s);
    s.count = count;
    x_.dropped[s.ref] = {count, condition};
    const RefState& r = refs_.emplace(s.ref, std::move(s)).first->second;
    if (here(r)) addHere(r.ref), view_.placed(r.ref, r.base, r.pos, r.rot);
    if (trade) trade->placed(r.ref);
    return r.ref;
}

void GameWorld::openBox(uint32_t id) {
    if (RefState* s = ref(lockRef(id))) s->locked = false;  // la ha abierto el amigo
    if (!menuOpen() && !hookMenu_) openHookMenu(GameMenu::kContainer, int(id), refName(id), "");
}

void GameWorld::openLocker() {
    if (!visiting_) openBox(kLockerRef);
    else if (trade) trade->ask(kLockerRef, true);
}

bool GameWorld::takeFromFriend(uint32_t box, uint32_t form, int n) {
    if (!visiting_ || !trade) return visiting_;
    if (lendable(form)) trade->takeFrom(box, form, n);
    else trade->refuse(false);
    return true;
}

bool GameWorld::leaveWithFriend(uint32_t form) {
    if (!visiting_) return true;
    if (trade && !trade->lookOnly() && lendable(form)) return true;
    if (trade) trade->refuse(true);
    return false;
}

void GameWorld::movedInBox(uint32_t box, uint32_t form, int put, float condition) {
    if (!trade) return;
    if (!visiting_) trade->boxChanged(box);
    else if (put > 0) trade->putIn(box, form, put, condition);
}

// ------------------------------------------------------------------ el trato

void FriendItems::start(Side side, const GameWorld* w) {
    side_ = side;
    loads_ = w ? w->loads() : 0;
    out_.clear(), wish_.clear(), inside_.clear(), moved_.clear(), offer_ = {};
    asked_ = shown_ = shop_ = 0;
    askedShop_ = false;
    boxNews_ = refused_ = changed_ = false;
}

void FriendItems::send(Deal::What what, uint32_t ref, Deal::Why why) {
    Deal d;
    d.what = what, d.ref = ref, d.why = why;
    send(d);
}

void FriendItems::boxTouched(uint32_t box) {
    if (all_) all_->boxTouched(box, this);
}

void FriendItems::update(GameWorld& w, f3net::Link& link) {
    world_ = &w;
    settle(w);
    const auto mail = link.takeMail();
    if (side_ == kNobody || w.loads() != loads_) return;
    struct Asking {  // lo que conteste el mundo, a este
        FriendTrades* all;
        Asking(FriendTrades* a, FriendItems* me, GameWorld& w, int seat) : all(a) { if (all) all->asking = me, w.guestSeat(seat); }
        ~Asking() { if (all) all->asking = nullptr; }
    } asking(side_ == kHost ? all_ : nullptr, this, w, seat_);
    for (const std::vector<uint8_t>& m : mail) {
        Deal d;
        if (f3net::SceneNews n; side_ == kGuest && f3net::unpackScene(m, n)) {
            w.visitScene(n);
            continue;
        }
        if (f3net::SceneNews n; side_ == kHost && f3net::unpackScene(m, n)) {
            if (n.what == f3net::SceneNews::What::kToast && !lookOnly_) w.friendDrinks(seat_, n.value != 0);
            continue;
        }
        if (f3net::Use u; f3net::unpackUse(m, u)) {
            if (side_ == kGuest) w.hostAnswers(u);
            else if (link.friendId() && !lookOnly_) hostUse(w, u);
            continue;
        }
        if (f3net::Cabin c; f3net::unpackCabin(m, c)) {
            if (heardCabin && link.friendId()) heardCabin(c);
            continue;
        }
        if (!f3net::unpackDeal(m, d)) continue;
        if (side_ == kGuest) asGuest(w, d);
        // Si ya se ha ido, lo que ha dejado se queda; lo que pedía, no
        else if (link.friendId() || d.what == Deal::What::kPutIn || d.what == Deal::What::kDrop) asHost(w, d);
    }
    for (const auto& [box, all] : wish_)
        for (size_t i = 0; i < all.size(); i += f3net::kMaxDealItems) {
            Deal d;
            d.what = Deal::What::kTakeFrom, d.ref = box;
            d.items.assign(all.begin() + long(i), all.begin() + long(std::min(all.size(), i + f3net::kMaxDealItems)));
            send(d);
        }
    wish_.clear();
    if (!offer_.items.empty() && !offerLate_ && std::chrono::steady_clock::now() - offeredAt_ > std::chrono::seconds(6)) {
        offerLate_ = true;  // y se sigue esperando: si al final contestan, vale
        if (tell) tell(help_text::kNoDeal);
    }
    if (std::exchange(refused_, false) && tell) tell(help_text::kStays);
    if (std::exchange(boxNews_, false) && shown_) shop_ ? showShop(w, shop_) : showInside(w, shown_);
    sendMoved(w);
    if (link.friendId())
        for (auto& bytes : out_) link.post(std::move(bytes));
    out_.clear();
}

void FriendItems::closed(f3net::Link& link) {
    const auto unheard = link.takeUnheard();
    if (!unheard.empty()) backLoads_ = loads_;
    for (const std::vector<uint8_t>& m : unheard)
        if (Deal d; f3net::unpackDeal(m, d)) back_.push_back(std::move(d));
}

void FriendItems::settle(GameWorld& w) {
    const std::vector<Deal> all = std::move(back_);
    back_.clear();
    if (all.empty() || w.loads() != backLoads_) return;
    for (const Deal& d : all) {
        if (d.what == Deal::What::kPutIn || d.what == Deal::What::kDrop) {
            for (const Goods& g : d.items) put(w.actorHooks(), P, g, true);
            changed_ = true;
        } else if (d.what == Deal::What::kGiven) {
            if (log) log("objetos: no le ha llegado al amigo, vuelve a su sitio");
            if (w.isLoose(d.ref)) w.putBack(d.ref, d.items[0].count, d.items[0].condition);
            else for (const Goods& g : d.items) put(w.actorHooks(), d.ref, g, true);
        } else if (d.what == Deal::What::kSold || d.what == Deal::What::kBought) {  // el trato no se ha cerrado: se deshace
            if (log) log("comercio: no le ha llegado al amigo, se deshace");
            ActorHooks& a = w.actorHooks();
            const uint32_t box = w.merchantStock(d.ref);
            const bool sold = d.what == Deal::What::kSold;
            if (sold) put(a, box, d.items[0], true);
            else a.removeItem(box, d.items[0].form, d.items[0].count, true);
            if (d.price > 0 && sold) a.removeItem(box, kCaps, d.price, true);
            else if (d.price > 0) a.addItem(box, kCaps, d.price, true);
        } else if (d.what == Deal::What::kDealt) {
            if (log) log("comercio: no le ha llegado al amigo, se deshace");
            ActorHooks& a = w.actorHooks();
            const uint32_t box = w.merchantStock(d.ref);
            for (size_t i = 0; i < d.items.size(); ++i)
                if (int(i) < d.given) a.removeItem(box, d.items[i].form, d.items[i].count, true);
                else put(a, box, d.items[i], true);
            if (d.price > 0) a.removeItem(box, kCaps, d.price, true);
            else if (d.price < 0) a.addItem(box, kCaps, -d.price, true);
        }
    }
}

// ------------------------------------------------------------------ el invitado

void FriendItems::ask(uint32_t ref, bool box) {
    if (side_ != kGuest) return;
    if (lookOnly_) {
        if (tell) tell(help_text::kLookOnly);
        return;
    }
    if (box) return asked_ = ref, askedShop_ = false, send(Deal::What::kOpen, ref);
    Deal d;
    d.what = Deal::What::kTake, d.ref = ref;
    const uint32_t base = world_ ? world_->baseOf(ref) : 0;
    d.items.push_back({base && world_->isMine(ref) ? world_->mineItem(base) : base, 1, 1});
    if (d.items[0].form) send(d);
}

void FriendItems::takeFrom(uint32_t box, uint32_t form, int n) {
    if (side_ == kGuest && n > 0) wish_[box].push_back({form, n, 1});
}

void FriendItems::putIn(uint32_t box, uint32_t form, int n, float condition) {
    if (side_ != kGuest) return;
    Deal d;
    d.what = Deal::What::kPutIn, d.ref = box, d.items.push_back({form, n, condition});
    send(d);
    changed_ = true;
}

void FriendItems::drop(uint32_t form, int n, float condition, uint32_t cell, const float pos[3]) {
    if (side_ != kGuest) return;
    Deal d;
    d.what = Deal::What::kDrop, d.place = cell, d.items.push_back({form, n, condition});
    std::memcpy(d.pos, pos, sizeof(d.pos));
    send(d);
    changed_ = true;
}

void FriendItems::askShop(uint32_t merchant) {
    if (side_ != kGuest) return;
    if (lookOnly_) {
        if (tell) tell(help_text::kLookOnly);
        return;
    }
    asked_ = merchant, askedShop_ = true;
    send(Deal::What::kShop, merchant);
}

// Aún no cambia nada de manos: se hace todo de una vez cuando contesta el anfitrión. Así un corte a medias no cuesta ni chapas ni cosas
void FriendItems::barter(uint32_t merchant, const std::vector<std::pair<uint32_t, int>>& buys, const std::vector<std::pair<uint32_t, int>>& sells, int total) {
    if (side_ != kGuest || lookOnly_ || !world_) return;
    if (!offer_.items.empty()) {
        if (tell) tell("Your last deal is not closed yet");
        return;
    }
    if (buys.size() + sells.size() > f3net::kMaxDealItems) {
        if (tell) tell("Too many different items in one deal");
        return;
    }
    ActorHooks& a = world_->actorHooks();
    Deal d;
    d.what = Deal::What::kOffer, d.ref = merchant, d.price = total, d.given = int(sells.size());
    for (const auto& [form, n] : sells) d.items.push_back({form, n, a.itemCondition(P, form)});
    for (const auto& [form, n] : buys) d.items.push_back({form, n, 1});
    if (d.items.empty()) return;
    send(d);
    offer_ = std::move(d);
    offeredAt_ = std::chrono::steady_clock::now(), offerLate_ = false;
}

bool FriendItems::answered(const Deal& d) {
    if (offer_.items.empty() || d.items.empty() || offer_.ref != d.ref) return false;
    offer_ = {};
    return true;
}

void FriendItems::refuse(bool leaving) {
    if (leaving && tell) tell(lookOnly_ ? help_text::kLookOnly : help_text::kNotHere);
    else refused_ = true;  // con todo el contenedor a la vez, se dice una vez
}

void FriendItems::toPlayer(GameWorld& w, const Deal& d) {
    for (const Goods& g : d.items) {
        put(w.actorHooks(), P, g, w.hookMenuOpen());
        if (w.crimeListener && d.ref < kPlaced) w.crimeListener->tookFromFriend(d.ref);
    }
    changed_ = true;
}

void FriendItems::asGuest(GameWorld& w, const Deal& d) {
    switch (d.what) {
        case Deal::What::kDoorOpen: case Deal::What::kDoorClosed:
            return w.visitDoorState(d.ref, d.what == Deal::What::kDoorOpen);
        case Deal::What::kGiven: return toPlayer(w, d);
        case Deal::What::kGone:
            if (w.isLoose(d.ref)) w.liftUp(d.ref);
            return;
        case Deal::What::kPlaced: w.putDown(d.ref, d.items[0].form, d.items[0].count, d.items[0].condition, d.place, d.pos); return;
        case Deal::What::kDealt: {
            if (!answered(d)) return;
            ActorHooks& a = w.actorHooks();
            for (size_t i = 0; i < d.items.size(); ++i)
                if (int(i) < d.given) a.removeItem(P, d.items[i].form, d.items[i].count, true);
                else put(a, P, d.items[i], true);
            if (d.price > 0) a.removeItem(P, kCaps, d.price, true);
            else if (d.price < 0) a.addItem(P, kCaps, -d.price, true);
            changed_ = true;
            return;
        }
        case Deal::What::kNo:
            if (asked_ == d.ref) asked_ = 0;
            if (answered(d) && tell) {
                if (d.why == Deal::Why::kNone) tell("They don't have enough caps");
                if (d.why == Deal::Why::kGone) tell("That is no longer for sale");
            }
            if (d.why == Deal::Why::kGone && w.isLoose(d.ref)) w.liftUp(d.ref);
            else if (d.why == Deal::Why::kLocked && tell) tell("Locked");
            else if (d.why == Deal::Why::kNotYours) refused_ = true;
            else if (d.why == Deal::Why::kNotAllowed && tell) tell(d.ref == kLockerRef ? help_text::kLockerFriends : help_text::kAskFirst);
            return;
        case Deal::What::kInside: {
            inside_.insert(inside_.end(), d.items.begin(), d.items.end());
            if (d.more) return;
            // Solo lo que cambia: el menú puede estar abierto
            ActorHooks& a = w.actorHooks();
            for (uint32_t form : a.itemsOf(d.ref))
                if (std::none_of(inside_.begin(), inside_.end(), [&](const Goods& g) { return g.form == form; }))
                    a.removeItem(d.ref, form, a.itemCount(d.ref, form), true);
            for (const Goods& g : inside_) {
                const int have = a.itemCount(d.ref, g.form);
                if (have > g.count) a.removeItem(d.ref, g.form, have - g.count, true);
                else if (have < g.count) a.addItem(d.ref, g.form, g.count - have, true);
                a.setItemCondition(d.ref, g.form, g.condition);
            }
            inside_.clear();
            if (asked_ == d.ref) asked_ = 0, askedShop_ ? w.openShop(d.ref) : w.openBox(d.ref);
            return;
        }
        default: return;
    }
}

// ------------------------------------------------------------------ el anfitrión

void FriendItems::doorChanged(uint32_t ref, bool open) {
    if (side_ == kHost) send(open ? Deal::What::kDoorOpen : Deal::What::kDoorClosed, ref);
}

using f3net::SceneNews;

void FriendItems::groupPlayed(uint32_t ref, int group) {
    SceneNews n;
    n.what = SceneNews::What::kAnim, n.ref = ref, n.value = uint32_t(group);
    send(n);
}

void FriendItems::refShown(uint32_t ref, bool on) {
    SceneNews n;
    n.what = SceneNews::What::kShow, n.ref = ref, n.value = on;
    send(n);
}

void FriendItems::refBroken(uint32_t ref, float left) {
    SceneNews n;
    n.what = SceneNews::What::kBreak, n.ref = ref, n.pos[0] = left;
    send(n);
}

void FriendItems::soundAt(uint32_t ref, uint32_t soun) {
    SceneNews n;
    n.what = SceneNews::What::kSound, n.ref = ref, n.value = soun;
    send(n);
}

void FriendItems::megatonGone() {
    SceneNews n;
    n.what = SceneNews::What::kRuin;
    send(n);
}

void FriendItems::sendMoved(GameWorld& w) {
    const auto now = std::chrono::steady_clock::now();
    if (moved_.empty() || now - movedAt_ < std::chrono::milliseconds(100)) return;
    movedAt_ = now;
    for (uint32_t id : moved_) {
        SceneNews n;
        n.what = SceneNews::What::kMove, n.ref = id, n.place = w.refCell(id);
        if (id >= kPlaced) n.value = w.refBase(id);  // allí puede no estar
        if (w.refPos(id, n.pos) && w.refRot(id, n.rot)) send(n);
    }
    moved_.clear();
}

void FriendItems::gone(uint32_t ref) {
    if (side_ == kHost) send(Deal::What::kGone, ref);
}

void FriendItems::placed(uint32_t ref) {
    if (side_ != kHost || !world_) return;
    Deal d;
    Goods g;
    if (!world_->lying(ref, g.form, g.count, g.condition) || !world_->refPos(ref, d.pos)) return;
    d.what = Deal::What::kPlaced, d.ref = ref, d.place = world_->refCell(ref), d.items.push_back(g);
    send(d);
}

void FriendItems::boxChanged(uint32_t box) {
    if (side_ == kHost && box && (box == shown_ || box == shop_)) boxNews_ = true;
}

void FriendItems::showInside(GameWorld& w, uint32_t box) {
    shown_ = box, shop_ = 0;
    sendInside(w, box);
}

// Primero la caja, y luego lo que lleva él, que también son sus chapas: al llegar eso, el invitado abre la tienda
void FriendItems::showShop(GameWorld& w, uint32_t merchant) {
    shown_ = w.merchantStock(merchant), shop_ = merchant;
    if (shown_ != merchant) sendInside(w, shown_);
    sendInside(w, merchant);
}

// Manda el anfitrión: comprueba que sigue habiendo y que le llegan las chapas. El precio es el del invitado, que depende de su
// Trueque y de sus ventajas; es fiarse de un amigo, como con el daño de sus armas
void FriendItems::hostTrade(GameWorld& w, const Deal& d) {
    ActorHooks& a = w.actorHooks();
    const uint32_t box = w.merchantStock(d.ref);
    const bool buys = d.what == Deal::What::kBuy;
    Goods g = d.items[0];
    g.count = 1;
    auto no = [&](Deal::Why why) {
        Deal n;
        n.what = Deal::What::kNo, n.ref = d.ref, n.why = why, n.items.push_back(g);
        send(n);
        boxNews_ = true;
    };
    if (w.lendKind(d.ref) != GameWorld::Lend::kShop) return no(Deal::Why::kGone);
    if (g.form == kCaps || !w.lendable(g.form)) return no(Deal::Why::kNotYours);
    const int inBox = a.itemCount(box, kCaps), own = box != d.ref ? a.itemCount(d.ref, kCaps) : 0;
    if (buys) {
        if (a.itemCount(box, g.form) <= 0) return no(Deal::Why::kGone);  // se ha adelantado el anfitrión
        g.condition = a.itemCondition(box, g.form);
        a.removeItem(box, g.form, 1, true);
        if (d.price > 0) a.addItem(box, kCaps, d.price, true);
    } else {
        if (inBox + own < d.price) return no(Deal::Why::kNone);
        put(a, box, g, true);
        const int first = std::min(inBox, d.price);
        if (first > 0) a.removeItem(box, kCaps, first, true);
        if (d.price > first) a.removeItem(d.ref, kCaps, d.price - first, true);
    }
    Deal done;
    done.what = buys ? Deal::What::kSold : Deal::What::kBought, done.ref = d.ref, done.price = d.price, done.items.push_back(g);
    send(done);
    if (shop_ == d.ref) boxNews_ = true;
    boxTouched(box);
}

// Lo mismo, con todo a la vez: o sale entero, o no se toca nada
void FriendItems::hostDeal(GameWorld& w, const Deal& d) {
    ActorHooks& a = w.actorHooks();
    const uint32_t box = w.merchantStock(d.ref);
    auto no = [&](Deal::Why why) {
        Deal n;
        n.what = Deal::What::kNo, n.ref = d.ref, n.why = why, n.items.push_back(d.items[0]);
        send(n);
        boxNews_ = true;
    };
    if (w.lendKind(d.ref) != GameWorld::Lend::kShop) return no(Deal::Why::kGone);
    std::map<uint32_t, int> takes;
    for (size_t i = 0; i < d.items.size(); ++i) {
        if (d.items[i].form == kCaps || !w.lendable(d.items[i].form)) return no(Deal::Why::kNotYours);
        if (int(i) >= d.given) takes[d.items[i].form] += d.items[i].count;
    }
    for (const auto& [form, n] : takes)
        if (a.itemCount(box, form) < n) return no(Deal::Why::kGone);  // se ha adelantado el anfitrión
    const int inBox = a.itemCount(box, kCaps), own = box != d.ref ? a.itemCount(d.ref, kCaps) : 0;
    if (inBox + own < -d.price) return no(Deal::Why::kNone);
    Deal done = d;
    done.what = Deal::What::kDealt;
    for (size_t i = size_t(d.given); i < done.items.size(); ++i) done.items[i].condition = a.itemCondition(box, done.items[i].form);
    for (size_t i = size_t(d.given); i < done.items.size(); ++i) a.removeItem(box, done.items[i].form, done.items[i].count, true);
    for (size_t i = 0; i < size_t(d.given); ++i) put(a, box, done.items[i], true);
    if (d.price > 0) a.addItem(box, kCaps, d.price, true);
    else if (d.price < 0) {
        const int first = std::min(inBox, -d.price);
        if (first > 0) a.removeItem(box, kCaps, first, true);
        if (-d.price > first) a.removeItem(d.ref, kCaps, -d.price - first, true);
    }
    send(done);
    if (shop_ == d.ref) boxNews_ = true;
    boxTouched(box);
}

void FriendItems::hostUse(GameWorld& w, const f3net::Use& u) {
    if (!askFirst_ || u.what == f3net::Use::What::kDoor) return w.guestUses(u);
    if (wants) wants();
    f3net::Use no;
    no.what = f3net::Use::What::kNo, no.ref = u.ref, no.why = f3net::Use::Why::kNotAllowed;
    use(no);
}

void FriendItems::sendInside(GameWorld& w, uint32_t box) {
    ActorHooks& a = w.actorHooks();
    Deal d;
    d.what = Deal::What::kInside, d.ref = box;
    for (uint32_t form : a.itemsOf(box)) {
        if (d.items.size() == f3net::kMaxDealItems) d.more = true, send(d), d.more = false, d.items.clear();
        if (const int n = a.itemCount(box, form); n > 0) d.items.push_back({form, std::min(n, f3net::kMaxGoods), a.itemCondition(box, form)});
    }
    send(d);
}

void FriendItems::asHost(GameWorld& w, const Deal& d) {
    using W = GameWorld::Lend;
    ActorHooks& a = w.actorHooks();
    const W kind = w.lendKind(d.ref);
    if (lookOnly_) return;
    // El armario del Vertibird, solo para los amigos guardados; ellos, sin más permiso. Lo que se deja no se rechaza, que se perdería
    const bool locker = d.ref == kLockerRef;
    if (locker && !lockerOpen_ && (d.what == Deal::What::kOpen || d.what == Deal::What::kTakeFrom)) {
        if (wantsLocker) wantsLocker();
        return send(Deal::What::kNo, d.ref, Deal::Why::kNotAllowed);
    }
    if (askFirst_ && !locker && (d.what == Deal::What::kTake || d.what == Deal::What::kOpen || d.what == Deal::What::kTakeFrom ||
                     d.what == Deal::What::kShop || d.what == Deal::What::kBuy || d.what == Deal::What::kSell || d.what == Deal::What::kOffer)) {
        if (wants) wants();
        Deal no;
        no.what = Deal::What::kNo, no.ref = d.ref, no.why = Deal::Why::kNotAllowed;
        if (f3net::priced(d.what) || f3net::whole(d.what)) no.items.push_back(d.items[0]);
        return send(no);
    }
    switch (d.what) {
        case Deal::What::kTake: {
            Deal give;
            Goods g;
            if (!w.lying(d.ref, g.form, g.count, g.condition) || g.form != d.items[0].form) return send(Deal::What::kNo, d.ref, Deal::Why::kGone);
            if (!w.mayLend(d.ref)) return send(Deal::What::kNo, d.ref, Deal::Why::kNotYours);
            w.liftUp(d.ref);
            give.what = Deal::What::kGiven, give.ref = d.ref, give.items.push_back(g);
            return send(give);
        }
        case Deal::What::kOpen:
        case Deal::What::kTakeFrom: {
            if (kind != W::kBox) return send(Deal::What::kNo, d.ref, Deal::Why::kGone);
            if (w.boxLocked(d.ref)) return send(Deal::What::kNo, d.ref, Deal::Why::kLocked);
            Deal give;
            give.what = Deal::What::kGiven, give.ref = d.ref;
            for (Goods g : d.items) {
                if (!w.lendable(g.form)) { send(Deal::What::kNo, d.ref, Deal::Why::kNotYours); continue; }
                g.count = std::min(g.count, a.itemCount(d.ref, g.form));
                if (g.count <= 0) continue;  // se ha adelantado el anfitrión
                g.condition = a.itemCondition(d.ref, g.form);
                a.removeItem(d.ref, g.form, g.count, true);
                give.items.push_back(g);
            }
            if (!give.items.empty()) send(give), boxTouched(d.ref);
            return showInside(w, d.ref);
        }
        case Deal::What::kShop:
            if (kind != W::kShop) return send(Deal::What::kNo, d.ref, Deal::Why::kGone);
            return showShop(w, d.ref);
        case Deal::What::kBuy: case Deal::What::kSell: return hostTrade(w, d);
        case Deal::What::kOffer: return hostDeal(w, d);
        case Deal::What::kPutIn:
            // Si el contenedor ya no está, a los pies del anfitrión: no se pierde nada
            for (const Goods& g : d.items)
                if (kind == W::kBox) put(a, d.ref, g, true);
                else if (float at[3]; w.refPos(P, at)) w.putDown(0, g.form, g.count, g.condition, w.playerCellId(), at);
            if (d.ref == shown_) boxNews_ = true;
            boxTouched(d.ref);
            return;
        case Deal::What::kDrop:
            for (const Goods& g : d.items)
                if (float at[3]; !w.putDown(0, g.form, g.count, g.condition, d.place, d.pos) && w.refPos(P, at)) w.putDown(0, g.form, g.count, g.condition, w.playerCellId(), at);
            return;
        default: return;
    }
}

}  // namespace f3
