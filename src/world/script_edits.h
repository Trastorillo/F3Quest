// Lo que los guiones cambian en los registros mientras se juega: formularios añadidos a una lista (AddFormToFormList:
// las armaduras de The Pitt valen para reparar las de saqueador), objetos añadidos a una lista por nivel
// (AddItemToLeveledList: los tenderos venden punga) y un tipo de agua que pasa a ser otro (RemapWaterType: el Potomac
// purificado de Broken Steel). Va en la partida: el guion que lo hace no lo repite. Seguro entre hilos (la vista monta
// celdas en otro).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace f3 {

struct AddedItem {
    int32_t level = 1;
    uint32_t item = 0;
    int32_t count = 1;
    template <class A>
    void persist(A& a) { io(a, level, item, count); }
};

struct ScriptEdits {
    std::map<uint32_t, std::vector<uint32_t>> forms;               // FLST -> lo añadido
    std::map<uint32_t, std::vector<AddedItem>> items;     // LVLI -> lo añadido
    std::map<uint32_t, uint32_t> water;                            // WATR -> por cuál se cambia
};

ScriptEdits scriptEdits();                 // copia, para guardarla
void setScriptEdits(const ScriptEdits& e);  // partida nueva o cargada
void addToFormList(uint32_t list, uint32_t form);
void addToLeveledList(uint32_t list, uint32_t item, int level, int count);
void remapWater(uint32_t from, uint32_t to);

std::vector<uint32_t> addedForms(uint32_t list);
std::vector<AddedItem> addedItems(uint32_t list);
uint32_t waterNow(uint32_t watr);  // el tipo que es ahora

std::shared_ptr<void> scriptEditsApart();  // mientras viva, este hilo tiene los suyos (como FaceState::apart)

}  // namespace f3
