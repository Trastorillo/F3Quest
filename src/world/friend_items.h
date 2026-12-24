// Coger y dejar objetos en la partida de un amigo (friend_visit.h): el invitado lleva encima lo suyo, lo que coge allí se va con
// él y desaparece de la partida del anfitrión, y lo que deja, se queda en ella. Manda el anfitrión, para que nada se duplique: el
// invitado pide y solo lo tiene cuando se lo dan (net/deal.h). No se puede coger lo que hace falta para sus misiones.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "net/deal.h"
#include "net/link.h"
#include "world/hooks.h"

namespace f3 {

class GameWorld;

class FriendItems : public VisitTrade {
public:
    enum Side { kNobody, kHost, kGuest };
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

    // Anfitrión con un desconocido: no coge nada sin permiso. Dejar sí puede
    void askFirst(bool on) { askFirst_ = on; }
    bool asksFirst() const { return askFirst_; }
    std::function<void()> wants;                 // ha querido coger algo y no se le ha dejado

    std::function<void(const std::string&)> tell, log;

    // ---- VisitTrade (lo llama GameWorld)
    void ask(uint32_t ref, bool box) override;
    void takeFrom(uint32_t box, uint32_t form, int n) override;
    void putIn(uint32_t box, uint32_t form, int n, float condition) override;
    void drop(uint32_t form, int n, float condition, uint32_t cell, const float pos[3]) override;
    void refuse(bool leaving) override;
    void doorChanged(uint32_t ref, bool open) override;
    void gone(uint32_t ref) override;
    void placed(uint32_t ref) override;
    void boxChanged(uint32_t box) override;

private:
    using Deal = f3net::Deal;
    void send(const Deal& d) { out_.push_back(d); }
    void send(Deal::What what, uint32_t ref, Deal::Why why = Deal::Why::kNone);
    void showInside(GameWorld& w, uint32_t box);
    void asHost(GameWorld& w, const Deal& d);
    void asGuest(GameWorld& w, const Deal& d);
    void toPlayer(GameWorld& w, const Deal& d);

    Side side_ = kNobody;
    GameWorld* world_ = nullptr;                 // el de la última vuelta (es él quien llama)
    uint32_t loads_ = 0;                         // el mundo con el que se empezó
    std::vector<Deal> out_;                      // por enviar
    std::vector<Deal> back_;                     // no llegaron: hay que devolverlos, si sigue siendo ese mundo
    uint32_t backLoads_ = 0;
    std::map<uint32_t, std::vector<f3net::Goods>> wish_;  // lo elegido en este fotograma, por contenedor
    uint32_t asked_ = 0;                         // contenedor que se va a abrir en cuanto digan qué hay
    std::vector<f3net::Goods> inside_;           // lo que va llegando de él
    uint32_t shown_ = 0;                         // anfitrión: el que está mirando el invitado
    bool askFirst_ = false;
    bool boxNews_ = false, refused_ = false, changed_ = false;
};

}  // namespace f3
