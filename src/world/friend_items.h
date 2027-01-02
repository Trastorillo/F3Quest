// Coger y dejar objetos en la partida de un amigo (friend_visit.h): el invitado lleva encima lo suyo, lo que coge allí se va con
// él y desaparece de la partida del anfitrión, y lo que deja, se queda en ella. Manda el anfitrión, para que nada se duplique: el
// invitado pide y solo lo tiene cuando se lo dan (net/deal.h). No se puede coger lo que hace falta para sus misiones.
#pragma once
#include <chrono>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "net/cabin.h"
#include "net/deal.h"
#include "net/link.h"
#include "net/scene.h"
#include "net/use.h"
#include "world/hooks.h"

namespace f3 {

class GameWorld;

class FriendTrades;

class FriendItems : public VisitTrade {
public:
    enum Side { kNobody, kHost, kGuest };
    // Con sitio para varios invitados: cuál es este, desde 0, y con quién comparte el mundo
    void share(FriendTrades* all, int seat) { all_ = all, seat_ = seat; }
    // Empieza (o acaba) con alguien. Los recados de antes de este mundo ya no cuentan
    void start(Side side, const GameWorld* w);
    Side side() const { return side_; }
    // En cada fotograma, después de Link::update: lo que ha llegado, y pedir lo que ha elegido el jugador
    void update(GameWorld& w, f3net::Link& link);
    // Al cerrar el enlace: lo que no llegó a su destino vuelve a donde estaba (settle, con el mundo delante)
    void closed(f3net::Link& link);
    void settle(GameWorld& w);
    void playerChanged() { changed_ = true; }  // salud, munición y desgaste durante el combate
    bool takeChanged() { return std::exchange(changed_, false); }  // el inventario del invitado ha cambiado: guardarlo

    // Anfitrión con un desconocido: sin permiso no coge nada, ni abre cerraduras, ni usa ordenadores. Dejar cosas y abrir puertas sí puede
    void askFirst(bool on) { askFirst_ = on; }
    bool asksFirst() const { return askFirst_; }
    // El invitado es Port Dev y solo mira: ni coge, ni deja, ni brinda. Lo saben los dos
    void onlyLook(bool on) { lookOnly_ = on; }
    bool lookOnly() const override { return lookOnly_; }
    // El armario del Vertibird (kLockerRef): si este invitado es amigo guardado del anfitrión
    void openLocker(bool yes) { lockerOpen_ = yes; }
    std::function<void()> wantsLocker;           // lo ha querido abrir y no lo es
    // Los asientos del Vertibird (cabin_crew.h), por el mismo camino
    void tellCabin(const f3net::Cabin& c) { if (side_ != kNobody) out_.push_back(f3net::packCabin(c)); }
    std::function<void(const f3net::Cabin&)> heardCabin;
    std::function<void()> wants;                 // ha querido algo de eso y no se le ha dejado

    std::function<void(const std::string&)> tell, log;

    // ---- VisitTrade (lo llama GameWorld)
    void ask(uint32_t ref, bool box) override;
    void takeFrom(uint32_t box, uint32_t form, int n) override;
    void putIn(uint32_t box, uint32_t form, int n, float condition) override;
    void drop(uint32_t form, int n, float condition, uint32_t cell, const float pos[3]) override;
    void askShop(uint32_t merchant) override;
    void barter(uint32_t merchant, const std::vector<std::pair<uint32_t, int>>& buys, const std::vector<std::pair<uint32_t, int>>& sells, int total) override;
    void refuse(bool leaving) override;
    void use(const f3net::Use& u) override;
    void doorChanged(uint32_t ref, bool open) override;
    void gone(uint32_t ref) override;
    void placed(uint32_t ref) override;
    void boxChanged(uint32_t box) override;
    void groupPlayed(uint32_t ref, int group) override;
    void refShown(uint32_t ref, bool on) override;
    void refMoved(uint32_t ref) override { if (side_ == kHost) moved_.insert(ref); }
    void refBroken(uint32_t ref, float left) override;
    void soundAt(uint32_t ref, uint32_t soun) override;
    void megatonGone() override;
    void whale(const f3net::SceneNews& n) override { send(n); }
    void said(const f3net::SceneNews& n) override { send(n); }
    void toast(bool drunk) override;
    void party(const f3net::Party& p) override;

private:
    using Deal = f3net::Deal;
    void send(const Deal& d) { out_.push_back(f3net::packDeal(d)); }
    void send(const f3net::SceneNews& n) { if (side_ == kHost) out_.push_back(f3net::packScene(n)); }
    void sendMoved(GameWorld& w);
    void send(Deal::What what, uint32_t ref, Deal::Why why = Deal::Why::kNone);
    void showInside(GameWorld& w, uint32_t box);
    void showShop(GameWorld& w, uint32_t merchant);
    void sendInside(GameWorld& w, uint32_t box);
    void hostTrade(GameWorld& w, const Deal& d);     // de uno en uno: los invitados con la 4.1 o anterior
    void hostDeal(GameWorld& w, const Deal& d);
    void hostUse(GameWorld& w, const f3net::Use& u);
    bool answered(const Deal& d);                // es del trato pedido: ya no está pendiente
    void asHost(GameWorld& w, const Deal& d);
    void asGuest(GameWorld& w, const Deal& d);
    void toPlayer(GameWorld& w, const Deal& d);

    void boxTouched(uint32_t box);                // para el otro invitado, que puede tener el mismo delante
    FriendTrades* all_ = nullptr;
    int seat_ = 0;
    Side side_ = kNobody;
    GameWorld* world_ = nullptr;                 // el de la última vuelta (es él quien llama)
    uint32_t loads_ = 0;                         // el mundo con el que se empezó
    std::vector<std::vector<uint8_t>> out_;      // por enviar, ya escritos: los tratos y lo del escenario, en su orden
    std::set<uint32_t> moved_;                   // lo que han movido los guiones: se cuenta a ratos, que puede ser en cada fotograma
    std::chrono::steady_clock::time_point movedAt_{};
    std::vector<Deal> back_;                     // no llegaron: hay que devolverlos, si sigue siendo ese mundo
    uint32_t backLoads_ = 0;
    std::map<uint32_t, std::vector<f3net::Goods>> wish_;  // lo elegido en este fotograma, por contenedor
    uint32_t asked_ = 0;                         // contenedor que se va a abrir en cuanto digan qué hay
    std::vector<f3net::Goods> inside_;           // lo que va llegando de él
    uint32_t shown_ = 0;                         // anfitrión: el que está mirando el invitado
    uint32_t shop_ = 0;                          // y de qué comerciante es, si está comprando
    bool askedShop_ = false;                     // asked_ es un comerciante
    Deal offer_;                                 // trato pedido sin contestar, si tiene objetos: no se pide otro hasta entonces
    std::chrono::steady_clock::time_point offeredAt_{};
    bool offerLate_ = false;                     // ya se ha dicho que no contestan
    bool askFirst_ = false, lookOnly_ = false, lockerOpen_ = false;
    bool boxNews_ = false, refused_ = false, changed_ = false;
};

// Los tratos del mundo con todos los invitados: lo que pasa se les cuenta a todos, y lo que contesta, a quien lo ha pedido. De visita solo
// vale el primero
class FriendTrades : public VisitTrade {
public:
    FriendTrades(FriendItems& first, FriendItems& second, FriendItems& third) : each_{&first, &second, &third} {}
    FriendItems* asking = nullptr;                // de quién es lo que se está resolviendo
    void boxTouched(uint32_t box, const FriendItems* by) {
        for (FriendItems* i : each_)
            if (i != by) i->boxChanged(box);
    }

    void ask(uint32_t ref, bool box) override { each_[0]->ask(ref, box); }
    void takeFrom(uint32_t box, uint32_t form, int n) override { each_[0]->takeFrom(box, form, n); }
    void putIn(uint32_t box, uint32_t form, int n, float condition) override { each_[0]->putIn(box, form, n, condition); }
    void drop(uint32_t form, int n, float condition, uint32_t cell, const float pos[3]) override { each_[0]->drop(form, n, condition, cell, pos); }
    void askShop(uint32_t merchant) override { each_[0]->askShop(merchant); }
    void barter(uint32_t merchant, const std::vector<std::pair<uint32_t, int>>& buys, const std::vector<std::pair<uint32_t, int>>& sells, int total) override { each_[0]->barter(merchant, buys, sells, total); }
    bool lookOnly() const override { return each_[0]->lookOnly(); }
    void refuse(bool leaving) override { each_[0]->refuse(leaving); }
    void toast(bool drunk) override { each_[0]->toast(drunk); }
    void use(const f3net::Use& u) override {
        if (asking && u.what != f3net::Use::What::kLock) asking->use(u);
        else for (FriendItems* i : each_) i->use(u);
    }
    void doorChanged(uint32_t ref, bool open) override { for (FriendItems* i : each_) i->doorChanged(ref, open); }
    void gone(uint32_t ref) override { for (FriendItems* i : each_) i->gone(ref); }
    void placed(uint32_t ref) override { for (FriendItems* i : each_) i->placed(ref); }
    void boxChanged(uint32_t box) override { for (FriendItems* i : each_) i->boxChanged(box); }
    void groupPlayed(uint32_t ref, int group) override { for (FriendItems* i : each_) i->groupPlayed(ref, group); }
    void refShown(uint32_t ref, bool on) override { for (FriendItems* i : each_) i->refShown(ref, on); }
    void refMoved(uint32_t ref) override { for (FriendItems* i : each_) i->refMoved(ref); }
    void refBroken(uint32_t ref, float left) override { for (FriendItems* i : each_) i->refBroken(ref, left); }
    void soundAt(uint32_t ref, uint32_t soun) override { for (FriendItems* i : each_) i->soundAt(ref, soun); }
    void megatonGone() override { for (FriendItems* i : each_) i->megatonGone(); }
    void said(const f3net::SceneNews& n) override { for (FriendItems* i : each_) i->said(n); }
    void whale(const f3net::SceneNews& n) override { for (FriendItems* i : each_) i->whale(n); }
    void party(const f3net::Party& p) override {
        if (asking) asking->party(p);
        else for (FriendItems* i : each_) i->party(p);
    }
    void partyAll(const f3net::Party& p) override { for (FriendItems* i : each_) i->party(p); }
    void partyTo(int seat, const f3net::Party& p) override { each_[seat]->party(p); }

private:
    FriendItems* each_[f3net::kGuests];
};

}  // namespace f3
