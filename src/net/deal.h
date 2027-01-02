// Lo que se dicen los dos juegos cuando el invitado coge o deja objetos en la partida del anfitrión. Manda el anfitrión: el
// invitado pide, él lo quita de su mundo y se lo da. Van como recados (Link::post): llegan todos, una vez y en orden. Aquí solo
// está el papel; qué se puede coger y qué se hace, en world/friend_items.
#pragma once
#include <cstdint>
#include <vector>

namespace f3net {

struct Goods {
    uint32_t form = 0;
    int count = 0;         // 1 a kMaxGoods
    float condition = 1;   // 0-1
};
constexpr int kMaxGoods = 1000000;
constexpr size_t kMaxDealItems = 90;       // los que caben en un recado

struct Deal {
    enum class What : uint8_t {
        // Del invitado
        kTake = 1,         // ref, items[0].form: ese objeto suelto
        kOpen = 2,         // ref: qué hay en ese contenedor o muerto
        kTakeFrom = 3,     // ref, items: sacar eso de ahí
        kPutIn = 4,        // ref, items: ya no lo tiene, lo ha metido ahí
        kDrop = 5,         // place, pos, items[0]: lo ha soltado ahí
        // Del anfitrión
        kGiven = 6,        // ref, items: es suyo, de ahí
        kInside = 7,       // ref, items: lo que hay dentro. more: sigue en el siguiente
        kNo = 8,           // ref, why
        kGone = 9,         // ref: ya no está en el suelo
        kDoorOpen = 11, kDoorClosed = 12,  // ref: puerta sin cambio de zona, solo del anfitrión
        kPlaced = 10,      // ref, place, pos, items[0]: hay uno nuevo en el suelo
        // Comerciar (2.5). El invitado pide el trato con el precio que le sale a él, y nada cambia de manos hasta que el anfitrión
        // contesta. ref: el comerciante. price: las chapas de todo
        kShop = 13,        // del invitado: qué vende (contesta kInside, primero de su caja y luego de él)
        kBuy = 14, kSell = 15,     // del invitado: items[0]
        kSold = 16, kBought = 17,  // del anfitrión: hecho. Se lo ha vendido al invitado, o se lo ha comprado
        // Un trato entero, con todo lo que se compra y se vende a la vez. Lo de arriba, de uno en uno, es de la 4.1 y anteriores:
        // el anfitrión aún lo atiende. Esas versiones no contestan a este
        kOffer = 18,       // del invitado. given: cuántos de items, los primeros, pone él. price: lo que paga, o lo que le dan si es negativo
        kDealt = 19        // del anfitrión: hecho, lo mismo
    } what = What::kOpen;
    enum class Why : uint8_t { kNone = 0, kGone = 1, kLocked = 2, kNotYours = 3, kNotAllowed = 4 } why = Why::kNone;
    bool more = false;
    uint32_t ref = 0, place = 0;           // place: la celda
    float pos[3] = {0, 0, 0};
    int price = 0;                         // va donde place: ningún trato lleva las dos cosas
    int given = 0;                         // y este donde pos
    std::vector<Goods> items;
};

inline bool whole(Deal::What w) { return w == Deal::What::kOffer || w == Deal::What::kDealt; }
inline bool priced(Deal::What w) { return w >= Deal::What::kBuy && w <= Deal::What::kBought; }

std::vector<uint8_t> packDeal(const Deal& d);
// false si está cortado, sobra algo o trae algo imposible
bool unpackDeal(const std::vector<uint8_t>& bytes, Deal& out);

}  // namespace f3net
