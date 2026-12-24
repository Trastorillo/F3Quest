// Cerraduras de las puertas con destino y quién las abre y las cierra (GameWorld, ver game_world.h).
//   - Las dos hojas de una puerta con destino comparten cerradura: en los datos solo una lleva XLOC (en las casas de
//     Megatón, la de dentro) y vale para los dos lados.
//   - Los dueños abren y cierran con sus paquetes (PKDT): al empezar, mientras están en el sitio o al acabar. Moira
//     abre la tienda de 8 a 20 y el resto del día la tiene cerrada.
//   - Una celda con dueño que no es pública es allanamiento mientras alguna de sus puertas con cerradura siga cerrada,
//     o si la abrió el jugador con la ganzúa.
#include <algorithm>
#include <cmath>

#include "world/game_world.h"

namespace f3 {
namespace {
// PKDT: puertas de la celda donde está el personaje
constexpr uint32_t kLockStart = 0x08, kLockEnd = 0x10, kLockHere = 0x20, kUnlockStart = 0x40, kUnlockEnd = 0x80,
                   kUnlockHere = 0x100;
}  // namespace

uint32_t GameWorld::lockRef(uint32_t id) {
    const RefState* s = ref(id);
    if (!s || !s->teleport || s->lockable || s->locked) return id;
    const uint32_t other = s->teleport;
    const RefState* o = ref(other);
    return o && (o->lockable || o->locked) ? other : id;
}

bool GameWorld::doorLocked(uint32_t door) {
    const RefState* s = ref(lockRef(door));
    return s && s->locked;
}

std::vector<uint32_t> GameWorld::loadDoorsOf(uint32_t cell) {
    std::vector<uint32_t> out;
    const uint32_t world = worldOfCell(cell);
    const auto& graph = doorGraph();
    auto g = graph.find(world ? world : cell);
    if (g == graph.end()) return out;
    for (const DoorLink& l : g->second)
        if (const RefState* s = ref(l.door); s && s->enabled && !s->inaccessible && cellOf(*s) == cell) out.push_back(l.door);
    return out;
}

bool GameWorld::cellShut(uint32_t cell) {
    if (!cell || cell == x_.guestCell) return false;
    for (uint32_t d : loadDoorsOf(cell)) {
        const uint32_t l = lockRef(d);
        if (ref(l)->locked || x_.pickedLocks.count(l)) return true;
    }
    return false;
}

// Las cerraduras que ese personaje maneja desde una celda: las suyas (o de su facción). Las que no son de nadie, solo
// en un interior: en la calle las hay de otros (la casa del jugador en Megatón).
std::vector<uint32_t> GameWorld::doorsKeptBy(uint32_t actor, uint32_t cell) {
    std::vector<uint32_t> doors = loadDoorsOf(cell), out;
    if (cell == player().cell)
        for (uint32_t id : doors_)
            if (const RefState* s = ref(id); s && cellOf(*s) == cell) doors.push_back(id);
    const uint32_t base = refBase(actor);
    for (uint32_t d : doors) {
        const uint32_t l = lockRef(d);
        const RefState* s = ref(l);
        if (!s->lockable) continue;
        uint32_t owner = refOwner(l);
        if (!owner) owner = refOwner(d);
        if (!owner) owner = cellOwnerData(cellOf(*s));
        const Record* r = owner ? esm_.byFormId(owner) : nullptr;
        const bool his = !owner ? !worldOfCell(cell)
                                : owner == base || (r && r->type == fourcc("FACT") && factionRank(actor, owner) >= 0);
        if (his) out.push_back(l);
    }
    return out;
}

void GameWorld::keepDoors(uint32_t actor, uint32_t cell, bool lock, bool force) {
    if (!cell) return;
    for (uint32_t l : doorsKeptBy(actor, cell)) {
        RefState* s = ref(l);
        // El jugador se quedó dentro por un fallo de antes: hasta que salga no se le cierra
        if (x_.guestCell && (cellOf(*s) == x_.guestCell || (s->teleport && refCell(s->teleport) == x_.guestCell))) continue;
        if (lock && !force && x_.pickedLocks.count(l)) continue;
        if (!lock || s->locked != lock) x_.pickedLocks.erase(l);
        if (s->locked == lock) continue;
        s->locked = lock;
        log("  " + name(actor) + (lock ? " cierra con llave " : " abre la cerradura de ") + name(l));
    }
}

// Un personaje que está con el jugador cambia de paquete (old != now) o sigue con el suyo
void GameWorld::packageDoors(uint32_t actor, const Package* old, const Package* now) {
    const RefState* a = ref(actor);
    if (!a || !here(*a)) return;
    const uint32_t cell = cellOf(*a);
    if (old != now) {
        if (old && old->flags & (kLockEnd | kUnlockEnd)) keepDoors(actor, cell, (old->flags & kLockEnd) != 0, false);
        if (now && now->flags & (kLockStart | kUnlockStart)) keepDoors(actor, cell, (now->flags & kLockStart) != 0, false);
    }
    if (now && now->flags & (kLockHere | kUnlockHere) && packageCell(actor, *now) == cell)
        keepDoors(actor, cell, (now->flags & kLockHere) != 0, true);
}

uint32_t GameWorld::packageCell(uint32_t actor, const Package& p) {
    if (p.locType == 1) return p.locRef;
    if (p.locType == 0)
        if (const RefState* m = p.locRef ? ref(p.locRef) : nullptr) return cellOf(*m);
    const RefState* a = ref(actor);
    return a ? a->homeCell : 0;
}

// Cómo tiene las puertas a esta hora alguien a quien no se ve: se repasa su último día, hora a hora, y vale lo último
// que hizo con cada una. Así no hace falta haberlo simulado (ni que la partida lo sepa).
void GameWorld::keeperDay(uint32_t actor) {
    RefState* a = ref(actor);
    if (!a || !a->enabled || hooks_.combat->isDead(actor)) return;
    const std::vector<uint32_t> packs = a->packages;
    std::vector<const Package*> fit;  // las condiciones, como están ahora
    for (uint32_t pid : packs)
        if (const Package* p = package(pid); p && evalConditions(p->conditions, actor, packageTarget(*p), rt_)) fit.push_back(p);
    const Package* fixed = a->package ? package(a->package) : nullptr;
    const double now = hour();
    std::map<uint32_t, std::pair<bool, bool>> last;  // celda -> cerrar, a la fuerza
    const Package* old = nullptr;
    for (int back = 24; back >= 0; --back) {
        const double h = std::fmod((back ? std::floor(now) - back + 1 : now) + 48, 24);
        const Package* p = fixed;
        for (size_t i = 0; !p && i < fit.size(); ++i)
            if (scheduleOk(*fit[i], h)) p = fit[i];
        if (p == old) continue;
        if (old) {
            const uint32_t from = packageCell(actor, *old);
            if (old->flags & (kLockEnd | kUnlockEnd)) last[from] = {(old->flags & kLockEnd) != 0, false};
            if (p && p->flags & (kLockStart | kUnlockStart)) last[from] = {(p->flags & kLockStart) != 0, false};
        }
        if (p && p->flags & (kLockHere | kUnlockHere)) last[packageCell(actor, *p)] = {(p->flags & kLockHere) != 0, true};
        old = p;
    }
    for (const auto& [cell, what] : last) keepDoors(actor, cell, what.first, what.second);
}

void GameWorld::updateKeepers(bool arriving) {
    if (inCharGen_) return;
    if (!actorsIndexed_) indexActors();
    keeperHour_ = int(hour());
    const std::vector<uint32_t> list = keepers_;
    for (uint32_t id : list) {
        const RefState* a = ref(id);
        // Con el jugador dentro manda lo que haga de verdad (packageDoors): no le cierra la tienda
        if (!arriving && a && !player().world && a->cell == player().cell) continue;
        keeperDay(id);
    }
}

// "Continuar si el jugador está cerca" (PKDT 0x200): al acabarse la hora, el tendero sigue con lo suyo hasta que el
// jugador se vaya. Solo frente a los paquetes que van detrás del suyo, y si lo único que ha cambiado es la hora.
bool GameWorld::staysForPlayer(uint32_t actor, uint32_t pick) {
    const RefState* a = ref(actor);
    if (arriving_ || !a || a->package || !a->current || player().world || a->cell != player().cell) return false;
    const Package* p = package(a->current);
    if (!p || !(p->flags & 0x200) || (p->flags & 0x400 && a->donePackages.count(p->id))) return false;
    auto at = std::find(a->packages.begin(), a->packages.end(), p->id);
    if (at == a->packages.end() || std::find(a->packages.begin(), at, pick) != at) return false;
    return evalConditions(p->conditions, actor, packageTarget(*p), rt_);
}

// Las partidas de antes: se entraba en cualquier sitio cerrado (la hoja de fuera no tenía cerradura) y no se podía
// salir. Si todas las puertas de donde está el jugador están cerradas, no pudo entrar de otra manera: se le abren, y
// hasta que salga ni se cierran ni es allanamiento.
void GameWorld::freeTrappedPlayer() {
    const uint32_t cell = player().cell;
    if (inCharGen_ || player().world) return;
    const std::vector<uint32_t> doors = loadDoorsOf(cell);
    if (doors.empty()) return;
    for (uint32_t d : doors)
        if (!doorLocked(d)) return;
    x_.guestCell = cell;
    for (uint32_t d : doors) {
        const uint32_t l = lockRef(d);
        ref(l)->locked = false;
        log("  " + name(l) + ": abierta, el jugador se había quedado encerrado");
    }
}

}  // namespace f3
