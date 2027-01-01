// Los que van en el Vertibird: quién pilota, quién va en cada asiento y cómo se cambian. Manda el anfitrión, y a un jugador solo le
// vale igual. Mueve el aparato quien pilota, en sus gafas, y los demás lo siguen (android/main.cpp). Aquí, sin red ni Android
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "net/cabin.h"

namespace f3 {

// Lo que se puede elegir en el menú de a bordo
struct CabinChoice {
    enum What { kLocker, kSeat, kOut, kCancel } what = kCancel;
    int seat = 0;
    std::string label;
};

class CabinCrew {
public:
    static constexpr int kSeats = 3;  // kVertibirdSeats
    enum Who : uint8_t { kNobody, kMe, kFriend, kOther };  // los amigos 0 y 1 de HelpSignal
    struct Mate {
        bool here = false, aboard = false;  // en la misma partida, y sentado en él
        bool look = false;                  // Port Dev, que solo mira
    };
    std::function<void(int to, const f3net::Cabin&)> send;
    std::function<void(int who)> wants;  // ese amigo pide los mandos, que los lleva el de estas gafas

    void update(bool guest, bool aboard, const Mate mates[2], double now);
    void hear(int from, const f3net::Cabin& c, double now);
    // El jugador quiere ese asiento, o dárselo a quien va en él si es el que pilota
    void want(int seat);

    bool known() const { return !guest_ || known_; }   // de invitado: el anfitrión reparte asientos (su versión sabe)
    int mine() const;                                   // el propio. -1: fuera
    int seatOf(int mate) const { return at(Who(kFriend + mate)); }
    Who pilot() const { return at_[0]; }
    bool flies() const { return mine() == 0; }
    std::vector<CabinChoice> choices(const std::string names[2], bool landed) const;
    std::string list(const std::string names[2]) const;  // quién va en cada uno

private:
    int at(Who w) const;
    bool canFly(Who w) const { return w == kMe || (knows_[w - kFriend] && !look_[w - kFriend]); }
    void board(Who w);
    void leave(Who w);
    void ask(Who w, int seat);
    void tellAll();
    Who at_[kSeats] = {kNobody, kNobody, kNobody};
    bool guest_ = false, aboard_ = false, known_ = false, changed_ = false;
    bool knows_[2] = {false, false}, look_[2] = {false, false}, here_[2] = {false, false};
    double boarded_[2] = {-100, -100};  // cuándo lo ha dicho él: su postura llega un poco después
};

}  // namespace f3
