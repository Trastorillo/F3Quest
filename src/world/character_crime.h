// Delitos y sigilo: lo que el personaje (CharacterSystem, src/world/character_crime.cpp) y el mundo (GameWorld,
// src/world/world_crime.cpp) se dicen. El personaje lleva la cuenta (delitos, recompensas, facciones enfadadas,
// celdas con otro dueño, testigos que lo ven); el mundo sabe de quién es cada cosa y quién está mirando.
// El personaje encuentra al mundo con dynamic_cast desde su WorldQuery: no hay que enchufar nada más.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

struct ScriptCode;
class CrimeListener;

class CrimeWorld {
public:
    virtual ~CrimeWorld() = default;
    CrimeListener* crimeListener = nullptr;  // lo pone el personaje
    virtual uint32_t refOwner(uint32_t ref) = 0;       // XOWN o SetOwnership (NPC_ o FACT); 0 de nadie
    virtual uint32_t cellOwnerData(uint32_t cell) = 0; // XOWN de la celda en el ESM
    virtual bool cellPublicData(uint32_t cell) = 0;    // DATA 0x20: sitio público
    virtual bool cellShut(uint32_t cell) = 0;          // alguna puerta con destino cerrada con llave, o forzada
    // Personajes vivos y despiertos de la celda del jugador que no son de los suyos y tienen línea de vista hasta él
    virtual std::vector<uint32_t> onlookers() = 0;
    virtual double hourNow() = 0;
    virtual double daysNow() = 0;                      // días de juego desde el principio
    virtual void attackPlayer(uint32_t actor) = 0;
    virtual bool fightingPlayer(uint32_t actor) = 0;   // está peleando con el jugador
    virtual void killActor(uint32_t actor, uint32_t killer) = 0;
    virtual void runPerkScript(const ScriptCode& sc, uint32_t target) = 0;  // guion incrustado de una ventaja
    virtual void activateDefault(uint32_t ref) = 0;     // activar sin preguntar por las ventajas
};

// Lo que el mundo avisa o pregunta al personaje
class CrimeListener {
public:
    virtual ~CrimeListener() = default;
    virtual void takingItem(uint32_t ref) = 0;                    // el jugador va a coger un objeto suelto
    virtual void tookFromFriend(uint32_t ref) { (void)ref; }      // de visita: algo suelto, o de ese contenedor
    virtual void actorKilled(uint32_t ref, uint32_t killer) = 0;
    // El jugador ha pegado a alguien (el combate, por GameWorld::actorHit): si no era hostil, es agresión
    virtual void actorAssaulted(uint32_t ref) { (void)ref; }
    virtual bool factionAngry(uint32_t faction) = 0;              // la facción ataca al jugador por sus delitos
    virtual bool pickpocket(uint32_t actor) = 0;                  // agachado, activa a alguien vivo: true, robarle
    virtual bool activateChoice(uint32_t ref) = 0;                // true: una ventaja da a elegir (menú abierto)
    virtual bool ignoresCrime(uint32_t actor) = 0;                // IgnoreCrime
    // Funciones de guion de delitos y de las ventajas Mister Sandman y Caníbal (world_funcs.cpp)
    virtual double crimeCall(const std::string& fn, uint32_t self, uint32_t form0, uint32_t form1, double num0,
                             double num1) = 0;
};

}  // namespace f3
