// Quién va en cada asiento del Vertibird (world/cabin_crew.h): lo reparte el anfitrión, y un invitado pide. Las versiones de antes no
// conocen este recado y lo tiran: para ellas el anfitrión sigue pilotando
#pragma once
#include <cstdint>
#include <vector>

#include "net/wire.h"

namespace f3net {

constexpr uint8_t kCabinTag = 0xFA;
struct Cabin {
    enum class What : uint8_t {
        kAsk = 1,    // del invitado: quiere el asiento seat; kAny: acaba de subir, el que toque
        kSeats = 2,  // del anfitrión: quién va en cada uno
        kWants = 3,  // del anfitrión, al invitado que pilota: el otro le pide los mandos
    } what = What::kAsk;
    enum Who : uint8_t { kNobody, kHost, kYou, kOther };  // para quien lo recibe
    static constexpr uint8_t kAny = 0xFF;
    uint8_t seat = kAny;
    uint8_t who[3] = {kNobody, kNobody, kNobody};
};

inline std::vector<uint8_t> packCabin(const Cabin& c) {
    Writer w;
    w.u8(kCabinTag), w.u8(uint32_t(c.what)), w.u8(c.seat);
    for (uint8_t p : c.who) w.u8(p);
    return w.out;
}

inline bool unpackCabin(const std::vector<uint8_t>& bytes, Cabin& out) {
    if (bytes.size() != 6 || bytes[0] != kCabinTag || bytes[1] < 1 || bytes[1] > 3 || (bytes[2] > 2 && bytes[2] != Cabin::kAny)) return false;
    Cabin c;
    c.what = Cabin::What(bytes[1]), c.seat = bytes[2];
    for (int i = 0; i < 3; ++i) {
        c.who[i] = bytes[size_t(3 + i)];
        if (c.who[i] > Cabin::kOther) return false;
        for (int k = 0; k < i; ++k)
            if (c.who[i] && c.who[i] == c.who[k]) return false;  // nadie va en dos
    }
    out = c;
    return true;
}

}  // namespace f3net
