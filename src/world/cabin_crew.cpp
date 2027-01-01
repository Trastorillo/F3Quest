#include "world/cabin_crew.h"

#include <algorithm>
#include <utility>

namespace f3 {
using f3net::Cabin;

int CabinCrew::at(Who w) const {
    for (int i = 0; i < kSeats; ++i)
        if (at_[i] == w) return i;
    return -1;
}

int CabinCrew::mine() const {
    if (!aboard_) return -1;
    const int i = at(kMe);
    return i >= 0 ? i : guest_ ? 1 : 0;
}

void CabinCrew::board(Who w) {
    if (at(w) >= 0) return;
    changed_ = true;
    if (w == kMe && !at_[0]) { at_[0] = w; return; }
    for (int i = 1; i < kSeats; ++i)
        if (!at_[i]) { at_[i] = w; return; }
    // Solo queda el del piloto: vuelve a él el anfitrión, que lo había dejado
    if (const int i = at(kMe); i > 0 && !at_[0]) at_[0] = kMe, at_[i] = w;
}

void CabinCrew::leave(Who w) {
    const int i = at(w);
    if (i < 0) return;
    changed_ = true, at_[i] = kNobody;
    // Sin piloto, lo coge el anfitrión. Y si es él quien se va, un invitado no se queda a los mandos de su Vertibird
    if (w != kMe && i == 0) {
        if (const int me = at(kMe); me > 0) at_[me] = kNobody, at_[0] = kMe;
    } else if (w == kMe && at_[0]) {
        at_[i] = std::exchange(at_[0], kNobody);
    }
}

void CabinCrew::ask(Who w, int seat) {
    const int from = at(w);
    if (from < 0 || seat < 0 || seat >= kSeats || seat == from) return;
    const Who owner = at_[seat];
    if (seat == 0 && w != kMe) {
        if (at(kMe) < 0 || !canFly(w)) return;
        if (owner == kMe) {
            if (wants) wants(w - kFriend);
            return;
        }
        if (owner) {
            Cabin c;
            c.what = Cabin::What::kWants;
            c.who[0] = seenBy(owner - kFriend, w), c.wide = c.who[0] > Cabin::kOther;
            if (send) send(owner - kFriend, c);
            return;
        }
    }
    if (from == 0 && owner && !canFly(owner)) return;
    at_[seat] = w, at_[from] = owner, changed_ = true;
    // El invitado que pilotaba se ha ido a un sitio libre: los mandos, para el anfitrión
    if (!at_[0] && w != kMe)
        if (const int me = at(kMe); me > 0) at_[me] = kNobody, at_[0] = kMe;
}

void CabinCrew::want(int seat) {
    if (!aboard_) return;
    if (!guest_) return ask(kMe, seat);
    if (!known_ || seat < 0 || seat >= seats()) return;
    Cabin c;
    c.seat = uint8_t(seat), c.wide = seat > 2;
    if (send) send(0, c);
}

// Quién es w para el invitado i: los otros van en orden
uint8_t CabinCrew::seenBy(int i, Who w) const {
    if (w == kNobody) return Cabin::kNobody;
    if (w == kMe) return Cabin::kHost;
    const int j = w - kFriend;
    return uint8_t(j == i ? Cabin::kYou : Cabin::kOther + (j < i ? j : j - 1));
}

void CabinCrew::tellAll() {
    changed_ = false;
    for (int i = 0; i < kMates; ++i) {
        if (!here_[i] || !knows_[i] || !send) continue;
        Cabin c;
        c.what = Cabin::What::kSeats;
        // Primero como lo entienden las versiones de antes, con lo que les cabe
        for (int s = 0; s < 3; ++s)
            if (const uint8_t w = seenBy(i, at_[s]); w <= Cabin::kOther) c.who[s] = w;
        send(i, c);
        c.wide = true;
        for (int s = 0; s < kSeats; ++s) c.who[s] = seenBy(i, at_[s]);
        send(i, c);
    }
}

void CabinCrew::update(bool guest, bool aboard, const Mate mates[kMates], double now) {
    if (guest != guest_) {
        guest_ = guest, aboard_ = known_ = changed_ = wide_ = false;
        for (int i = 0; i < kMates; ++i) knows_[i] = look_[i] = here_[i] = false, boarded_[i] = -100;
        std::fill(at_, at_ + kSeats, kNobody);
    }
    const bool was = std::exchange(aboard_, aboard);
    if (guest_) {
        if (aboard == was) return;
        known_ = wide_ = false;
        std::fill(at_, at_ + kSeats, kNobody);
        if (aboard && send && !mates[0].look) send(0, Cabin());
        return;
    }
    if (aboard != was) aboard ? board(kMe) : leave(kMe);
    for (int i = 0; i < kMates; ++i) {
        here_[i] = mates[i].here, look_[i] = mates[i].look;
        if (!here_[i]) knows_[i] = false, boarded_[i] = -100;
        const Who w = Who(kFriend + i);
        if (here_[i] && mates[i].aboard) board(w);
        else if (!here_[i] || now - boarded_[i] > 2) leave(w);
    }
    if (changed_) tellAll();
}

void CabinCrew::hear(int from, const Cabin& c, double now) {
    if (from < 0 || from >= kMates) return;
    using W = Cabin::What;
    if (guest_) {
        if (from || !aboard_) return;
        if (c.what == W::kWants) { if (wants) wants(c.who[0] == Cabin::kOther2 ? 2 : 1); }
        else if (c.what == W::kSeats) {
            // Todavía no sabía que se ha subido: ya llegará otro
            if ((wide_ && !c.wide) || std::find(c.who, c.who + kSeats, uint8_t(Cabin::kYou)) == c.who + kSeats) return;
            constexpr Who kHere[] = {kNobody, kFriend, kMe, kOther, kOther2};
            for (int i = 0; i < kSeats; ++i) at_[i] = kHere[c.who[i]];
            known_ = true, wide_ = c.wide;
        }
        return;
    }
    if (c.what != W::kAsk) return;
    const Who w = Who(kFriend + from);
    knows_[from] = here_[from] = true;
    if (c.seat == Cabin::kAny) boarded_[from] = now, board(w), changed_ = true;
    else ask(w, c.seat);
}

std::vector<CabinChoice> CabinCrew::choices(const std::string names[kMates], bool landed) const {
    std::vector<CabinChoice> out;
    const int me = mine();
    if (me < 0) return out;
    if (known()) {
        out.push_back({CabinChoice::kLocker, 0, "Open the locker"});
        constexpr const char* const kMove[kSeats] = {"Take the controls", "Move to the front passenger seat", "Move to the right back seat", "Move to the left back seat"};
        for (int s = 0; s < seats(); ++s) {
            if (s == me) continue;
            const Who w = at_[s];
            const std::string name = w >= kFriend ? names[w - kFriend] : std::string();
            if (!w || w == kMe) {
                if (s || !guest_) out.push_back({CabinChoice::kSeat, s, kMove[s]});
            } else if (me == 0) {
                // Un invitado no sabe si el otro puede: lo decide el anfitrión
                if (guest_ || canFly(w)) out.push_back({CabinChoice::kSeat, s, "Give the controls to " + name});
            } else if (s == 0) {
                out.push_back({CabinChoice::kSeat, s, guest_ ? "Ask " + name + " for the controls" : std::string(kMove[0])});
            } else {
                out.push_back({CabinChoice::kSeat, s, "Swap seats with " + name});
            }
        }
    }
    if (landed) out.push_back({CabinChoice::kOut, 0, "Get out"});
    out.push_back({CabinChoice::kCancel, 0, "Cancel"});
    return out;
}

std::string CabinCrew::list(const std::string names[kMates]) const {
    constexpr const char* const kNames[kSeats] = {"Pilot", "Front seat", "Right back seat", "Left back seat"};
    std::string s;
    for (int i = 0; i < kSeats; ++i) {
        const Who w = known() ? at_[i] : i == mine() ? kMe : kNobody;
        if (w) s += (s.empty() ? "" : "\n") + std::string(kNames[i]) + ": " + (w == kMe ? std::string("you") : names[w - kFriend]);
    }
    return s;
}

}  // namespace f3
