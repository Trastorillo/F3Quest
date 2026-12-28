// Inventario: lo que lleva cada personaje (y el jugador) y lo que hay en cada contenedor, qué lleva puesto, y lo que
// el juego sabe de cada objeto (nombre, peso, valor, ranuras del cuerpo, efectos al usarlo).
//
// Todo sale del ESM del usuario: los CNTO de NPC_ y CONT (con las plantillas TPLT y las listas LVLI resueltas), y
// los registros de cada objeto (WEAP, ARMO, AMMO, MISC, KEYM, ALCH, BOOK, NOTE).
#pragma once
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"

namespace f3 {

enum class ItemKind { None, Weapon, Apparel, Aid, Misc, Ammo, Book, Key, Note };

// Efecto de un objeto que se usa (ALCH): un valor de actor que sube o baja
struct ItemEffect {
    uint32_t mgef = 0;
    int av = -1;
    float magnitude = 0;
    int duration = 0;       // segundos (0: al momento)
    bool detrimental = false;
    bool recover = false;   // pasado el tiempo, vuelve a como estaba (modificador temporal)
};

struct ItemInfo {
    uint32_t form = 0;
    uint32_t type = 0;      // tipo de registro
    ItemKind kind = ItemKind::None;
    std::string edid, name, icon;  // name en UTF-8 (FULL)
    float weight = 0;
    int value = 0;
    int health = 0;         // estado máximo (armas y ropa)
    uint32_t slots = 0;     // ARMO BMDT: ranuras del cuerpo que ocupa
    bool powerArmor = false;  // ARMO BMDT, indicador 0x20: servoarmadura (también sus cascos)
    bool playable = true;   // ARMO no jugable (el Pip-Boy, el guante): no sale en la lista ni se quita. WEAP no jugable (el láser de
                            // una torreta, las de los compañeros): solo para quien la lleva; no se saquea
    bool lootable() const { return playable || kind != ItemKind::Weapon; }
    float dr = 0;           // resistencia al daño (ARMO DNAM)
    int damage = 0;         // WEAP: daño base
    uint32_t ammo = 0;      // WEAP: munición (NAM0)
    int clip = 0;
    bool thrown = false;    // WEAP: granada (animación de lanzar)
    int bookSkill = -1;     // BOOK: código de la habilidad que enseña, o -1
    uint32_t script = 0;
    uint32_t repairList = 0;  // WEAP y ARMO REPL: FLST de lo que sirve para repararlo
    std::vector<uint32_t> noteQuests;  // NOTE ONAM: misiones con las que tiene que ver
    std::vector<ItemEffect> effects;
    std::string text;       // NOTE: texto (TNAM), UTF-8
    int noteType = 1;       // NOTE DATA: 0 sonido, 1 texto, 2 imagen, 3 voz (TNAM tema, SNAM quien habla)
    uint32_t noteTopic = 0, noteSpeaker = 0;
    bool quest = false;     // objeto de misión (no se puede soltar)
};

// Ranuras del cuerpo (ARMO BMDT)
namespace slot {
constexpr uint32_t Head = 0x1, Hair = 0x2, UpperBody = 0x4, LeftHand = 0x8, RightHand = 0x10, Weapon = 0x20,
                   PipBoy = 0x40, Backpack = 0x80, Necklace = 0x100, Headband = 0x200, Hat = 0x400,
                   EyeGlasses = 0x800, NoseRing = 0x1000, Earrings = 0x2000, Mask = 0x4000;
}

class ItemDb {
public:
    explicit ItemDb(const EsmFile& esm) : esm_(esm) {}
    const EsmFile& esm() const { return esm_; }
    // Datos del objeto (se leen la primera vez). nullptr si el formID no es un objeto que se pueda llevar.
    const ItemInfo* item(uint32_t form);
    static bool isItemType(uint32_t recordType);
    // Lista de nivel (LVLI) -> objetos de verdad, para un personaje de nivel level. Un objeto que no es lista sale tal
    // cual. Se añaden a out (formID, cantidad).
    void resolve(uint32_t form, int count, int level, std::vector<std::pair<uint32_t, int>>& out, int depth = 0);
    // Contenido inicial de un NPC_ (con su plantilla de inventario) o de un CONT, ya resuelto
    // lists false: sin lo que sale de listas por nivel
    std::vector<std::pair<uint32_t, int>> contents(uint32_t baseForm, int level, bool lists = true);
    // Lo que suelta al morir (INAM de NPC_ y CREA, que con plantilla va con sus rasgos): no lo lleva encima en vida
    std::vector<std::pair<uint32_t, int>> deathItems(uint32_t baseForm, int level);
    // Formularios de una lista FLST (vacío si no lo es)
    std::vector<uint32_t> formList(uint32_t form) const;
    std::mt19937& rng() { return rng_; }

private:
    const EsmFile& esm_;
    std::unordered_map<uint32_t, ItemInfo> items_;
    std::unordered_map<uint32_t, bool> missing_;
    std::mt19937 rng_{12345};
    void contentsRec(const Record& r, int level, std::vector<std::pair<uint32_t, int>>& out, int depth, bool lists);
};

struct InvEntry {
    uint32_t form = 0;
    int count = 0;
    bool equipped = false;
    float condition = 1;  // estado (0-1) de armas y ropa
    template <class A>
    void persist(A& a);  // src/world/savegame.cpp
};

class Inventory {
public:
    // Devuelve la cantidad de verdad añadida o quitada
    int add(uint32_t form, int count, float condition = 1);
    int remove(uint32_t form, int count);
    int count(uint32_t form) const;
    void clear() { items_.clear(); }
    // Ponerse o quitarse algo. Ponerse ropa quita la que ocupa alguna de sus ranuras; un arma quita la otra.
    // Si no lo tiene, se le da uno (como EquipItem del juego). false si no se puede poner.
    bool equip(ItemDb& db, uint32_t form);
    bool unequip(ItemDb& db, uint32_t form);
    bool equipped(uint32_t form) const;
    // Lo que se pone al empezar un personaje: la primera ropa de cada ranura y la primera arma
    void autoEquip(ItemDb& db);
    float weight(ItemDb& db) const;
    // Lo que pesa lo que lleva puesto (ropa y arma), que es lo que frena al moverse. Como en el juego, cuentan todas las
    // copias iguales que se lleven, salvo de lo que se lanza, que cuenta una
    float equippedWeight(ItemDb& db) const;
    // ARMO puestas, en orden (para montar el cuerpo)
    std::vector<uint32_t> equippedArmor(ItemDb& db) const;
    uint32_t equippedWeapon(ItemDb& db) const;
    float condition(uint32_t form) const;
    void setCondition(uint32_t form, float c);
    const std::vector<InvEntry>& items() const { return items_; }

private:
    friend class CharacterSystem;  // guardar y cargar
    std::vector<InvEntry> items_;
};

}  // namespace f3
