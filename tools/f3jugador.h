// Jugador de prueba que hace lo mismo que android/main.cpp (updatePlayer): cabeza fuera del centro de la zona de juego y
// girada, choques, lo que se mira de cerca, una A por pulsación, levantarse con el stick. Los otros pilotos atraviesan
// paredes, activan lo que quieren y se sientan de golpe. "f3info partida ... --jugador <pasos>".
//
// Pasos, separados por ';':
//   andar <EDID|formID|x,y> [parada]   por la malla de navegación, abriendo puertas
//   usar <EDID|formID>        se acerca, lo mira y pulsa A (falla si en 40 s no lo tiene delante)
//   mirar <EDID|formID> / pulsar       A a lo que tenga delante, sea lo que sea
//   esperar <s> / etapa <misión> <n> [s]   falla si no llega en ese tiempo (300). Un fallo acaba la partida
//   levantar                  suelta el stick y lo empuja 0,8 s / empujar <s>: lo mantiene desde ya
//   sentado / depie           falla si no lo está, para el mundo o para la vista
//   cabeza <x> <z> <grados>   dónde está la cabeza en la zona de juego (m) y su giro
//   noquear <EDID>            se acerca y le pega puñetazos de verdad (golpe del mando) hasta que cae
//   pelear <EDID> [s]        lo mismo unos segundos (10), y lo deja a medias
//   pegar <EDID> [veces] / machacar <s>   pulsa A sin parar mientras sigue con lo demás (0: no)
//   elige <texto>             en los menús, el botón que lo contenga (se acumulan; "elige" solo: borra)
//   opcion <n>                en los avisos con botones, siempre esa (-1: la primera)
//   disparar [no] / disparar <ref> [s] [alto] [sobre]   a los enemigos que vea mientras sigue / a ese objeto hasta que cae,
//                             desaparece o se va, con el arma a esa altura del suelo (110) y apuntando a eso por encima de él (6)
//   cazar <ref> <ref>...      va a por cada uno hasta que no queda ninguno en pie (90 s)
//   vigilar <s> <ref>...      quieto, y dice dónde está cada uno cada 5 s
//   experto / equipar <EDID>  puntería de partida avanzada / se pone el arma
//   quitar <ref>              le quita la colisión a mano. NO lo hace el juego: es para seguir
// Lo suelto que lo frena lo aparta de un empujón al andar, con lo mismo que las gafas (world/loose.h), y lo dice.
//   guardar <f> / cargar <f> / pipboy / fin
//   habilidades <a,b,c>       las que se eligen al acabar ("small_guns"; sin él, las que vengan puestas)
//   cuando <momento> <botones>   se apunta y se pulsan al llegar el momento: pregunta:N (la del examen, sin contestar),
//                             tras:N (1 s después de contestarla), sentado, etapa:N (1 s después), habilidades.
//                             Botones: M menú, Y, B, X, A, stick u d l r, '.' un segundo. La pausa guarda y carga de verdad
#pragma once
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/game_world.h"
#include "world/loose.h"
#include "world/menu_buttons.h"
#include "world/navmesh.h"

namespace f3 {

class VrPlayer {
public:
    VrPlayer(const EsmFile& esm, const QuestDb& db, GameWorld& w, const std::string& steps);
    std::function<const CellScene*()> scene;
    std::function<CollisionWorld*()> collision;
    void setCharacter(CharacterSystem* c);  // sus menús (pausa, Pip-Boy, habilidades), con los botones
    bool drives() const;  // el menú abierto lo lleva este jugador, y no se cierra solo
    void checkSkills();   // al final: tres habilidades, y las pedidas

    // Lo que la vista recibe del mundo
    void moved(const float pos[3], float yaw);
    void sat(SitPhase phase);
    void doorSet(uint32_t ref, bool open);
    void objectMoved(uint32_t ref);  // el mundo lo ha puesto en otro sitio (al cargar, donde quedó)
    bool doorMoving(uint32_t ref) const;

    void frame(float t, float dt);  // antes de world.tick
    bool done() const { return at_ >= steps_.size(); }
    bool over() const { return over_; }  // paso "fin": se acaba la partida
    uint32_t punching() const { return punch_; }  // a quien está pegando
    uint32_t shooting() const { return aim_ ? aim_ : defend_ ? 0x14u : 0u; }  // a qué dispara (0x14: a cualquier enemigo)
    // A un objeto: a qué altura del suelo se lleva el arma y cuánto por encima de su origen se apunta
    float gunHeight() const { return gunZ_; }
    float aimHeight() const { return aimZ_; }
    std::function<bool(uint32_t)> down;            // ¿está en el suelo?
    int failures() const { return failures_; }

private:
    void say(const std::string& s) const;
    void fail(const std::string& s);
    uint32_t find(const std::string& s) const;
    bool variable(uint32_t owner, const std::string& name, uint32_t& index) const;  // de su guion
    void head(float out[3]) const;
    void layers() const;
    uint32_t aim(int* door) const;
    void turnTo(const float to[3]);
    bool walkTo(const float to[3], float stop);
    void next() { ++at_, began_ = -1; }
    void step();
    void pressMenu();
    void watch();        // los "cuando"
    void pickSkills();
    void buttons();      // pipboyUpdate y GameVr::update
    void saves();
    std::string menuId() const;

    const EsmFile& esm_;
    const QuestDb& db_;
    GameWorld& w_;
    NavWorld nav_;
    std::vector<std::vector<std::string>> steps_;
    size_t at_ = 0;
    float t_ = 0, dt_ = 0, began_ = -1;
    int failures_ = 0;
    bool over_ = false;
    // Como App
    float player_[3] = {0, 0, 0}, yaw_ = 0, velZ_ = 0;
    float headX_ = 0, headZ_ = 0, headYaw_ = 0;  // unidades del juego, radianes
    float cine_[3] = {0, 0, 0}, cineYaw_ = 0;
    bool placed_ = false, headToPlayer_ = false, sitting_ = false, seatPlace_ = false;
    bool standArmed_ = false;
    float standHold_ = 0;
    bool useLatched_ = false, useTaken_ = false, selectLatched_ = false;
    // Mandos de este fotograma: dirección del stick en el mundo y A
    float stick_[2] = {0, 0};
    bool a_ = false;
    uint32_t got_ = 0;  // "usar": lo último que ha respondido a la A
    int ignored_ = 0;
    uint32_t punch_ = 0, aim_ = 0;
    bool defend_ = false, falling_ = false;
    float fellFrom_ = -1e9f;
    float pushUntil_ = -1, mash_ = 0, mashUntil_ = -1;
    std::vector<NavPoint> path_;
    float aimFrom_[3] = {0, 0, 0}, gunZ_ = 110, aimZ_ = 6;
    LooseObjects loose_;
    const CellScene* looseIn_ = nullptr;  // de qué escena es lo que se mueve
    void looseScene();
    int looseAt(uint32_t ref) const;
    float stuck_[3] = {0, 0, 0};  // dónde estaba al moverse de verdad por última vez, y cuándo
    float pathAt_ = -100, lastPress_ = -100, menuSince_ = -1;
    std::vector<std::string> prefer_;
    std::set<std::string> chosen_;
    int option_ = -1;
    CharacterSystem* cs_ = nullptr;
    MenuButtons press_;
    int selected_ = 0;
    std::string shown_;   // el menú del mundo que se ve
    struct When { std::string what, keys; int n = 0; bool done = false; float since = -1; };
    std::vector<When> whens_;
    std::string keys_;    // por pulsar
    char key_ = 0;
    float keyAt_ = 0;
    bool acceptLatched_ = true;
    int asked_ = 0;       // preguntas del examen vistas
    std::string heldMenu_;  // la pregunta que había al empezar a pulsar botones, que tiene que seguir igual
    int heldSelected_ = 0;
    bool guard_ = false;
    std::vector<std::string> want_;
    std::vector<std::vector<uint8_t>> slots_;
    bool saveAsked_ = false, loadAsked_ = false;
    struct Swing { int placement; float at; };
    std::vector<Swing> swings_;
};

}  // namespace f3
