// Mundo en marcha: lo que pasa donde el jugador no mira (GameWorld, ver game_world.h).
//   - Los personajes persistentes siguen su horario: al llegar el jugador a un sitio, cada uno está donde lo tendría
//     su paquete a esa hora; los que iban de camino por un guion llegan al cabo de un rato.
//   - Pasean, patrullan y se sientan cerca de su sitio (vagar, sandbox, patrulla).
//   - Los que siguen al jugador cruzan las puertas con él.
//   - Las celdas en las que hace tres días que no entra se restablecen (los muertos que reaparecen, los contenedores).
//   - Objetos que se cogen, contenedores y cadáveres; marcadores del mapa, viaje rápido y pasar el tiempo.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/esm_text.h"
#include "world/game_world.h"
#include "world/inventory.h"
#include "world/leveled.h"
#include "world/player_stats.h"
#include "world/weapon.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

constexpr uint8_t kFind = 0, kFollow = 1, kEscort = 2, kEat = 3, kSleep = 4, kWander = 5, kTravel = 6, kAccompany = 7,
                  kFlee = 10, kSandbox = 12, kPatrol = 13, kDialogue = 15;
// Lo que un sandbox no deja hacer (PKDT, a partir del byte 8)
enum : uint16_t { kNoEat = 1, kNoSleep = 2, kNoTalk = 4, kNoIdleMarkers = 8, kNoFurniture = 16, kNoWander = 32 };
constexpr float kSpotReach = 10;    // a un marcador de gestos se llega del todo
constexpr uint32_t kPersistent = 0x400;
constexpr uint32_t kMapMarkerBase = 0x10;
constexpr float kAwaySeconds = 20;    // lo que tarda en llegar un personaje al que no se ve
constexpr float kFollowReach = 4000;  // los compañeros más lejos se quedan
constexpr uint32_t kNorthMarkerBase = 3;  // STAT NorthMarker
constexpr float kDiscover = 2000;     // a qué distancia se descubre un marcador del mapa

float flat(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

}  // namespace

// ---------------------------------------------------------------- horarios

bool GameWorld::scheduleOk(const Package& p, double atHour) {
    if (p.startHour >= 0) {
        double d = atHour - p.startHour;
        if (d < 0) d += 24;
        if (d >= (p.duration > 0 ? p.duration : 24)) return false;
    }
    if (p.month >= 0 && int(rt_.getGlobal(monthGlob_)) != p.month) return false;
    if (p.date > 0 && int(rt_.getGlobal(dayGlob_)) != p.date) return false;
    if (p.weekDay >= 0) {
        // Día de la semana de la fecha del juego (0 domingo), con la fórmula de Sakamoto
        static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
        int y = int(rt_.getGlobal(yearGlob_)), m = int(rt_.getGlobal(monthGlob_)), d = int(rt_.getGlobal(dayGlob_));
        if (m < 2) --y;
        int w = (y + y / 4 - y / 100 + y / 400 + t[std::clamp(m, 0, 11)] + d) % 7;
        bool ok = p.weekDay < 7    ? w == p.weekDay
                  : p.weekDay == 7 ? w >= 1 && w <= 5
                  : p.weekDay == 8 ? w == 0 || w == 6
                  : p.weekDay == 9 ? w == 1 || w == 3 || w == 5
                                   : w == 2 || w == 4;
        if (!ok) return false;
    }
    return true;
}

// Dónde pasa el tiempo un personaje con este paquete: celda, punto y a qué distancia puede andar de él
bool GameWorld::packagePlace(RefState& a, const Package& p, uint32_t& cell, float pos[3], float& radius) {
    radius = p.radius;
    auto at = [&](uint32_t id) {
        RefState* m = id == QuestRuntime::kPlayerRef ? nullptr : ref(id);
        if (!m || m->ref == a.ref || !m->cell) return false;
        cell = m->cell;
        std::memcpy(pos, m->pos, sizeof(m->pos));
        return true;
    };
    const bool target = p.targetType == 0 && p.target;
    if (p.type == kFollow || p.type == kAccompany) return target && at(p.target);
    // Hablarle en una celda (locType 1): le espera dentro (Midea en su chabola, DLC01Quest02)
    if (p.type == kDialogue && p.locType != 1) return p.locType == 0 && p.locRef && at(p.locRef);
    if (p.locType == 0) return p.locRef && at(p.locRef);
    if (p.locType == 1) {  // en una celda: si ya está en ella, ahí mismo
        const Record* c = esm_.byFormId(p.locRef);
        if (a.cell == p.locRef || !c || c->type != fourcc("CELL") || worldOfCell(c->formId)) return false;
        NavPoint q;
        const float zero[3] = {0, 0, 0};
        if (!nav().randomNear({c->formId}, zero, 1e7f, a.ref, q)) return false;
        cell = c->formId;
        for (size_t i = 0; i < 3; ++i) pos[i] = q[i];
        radius = 1e7f;
        return true;
    }
    if (p.locType == 6) return a.linkedRef && at(a.linkedRef);
    if (OwnSpot s; packageSpot(a, p, s)) {
        cell = s.cell;
        std::memcpy(pos, s.pos, sizeof(s.pos));
        return true;
    }
    return target && at(p.target);
}

GameWorld::OwnSpot GameWorld::spotNow(const RefState& a) {
    OwnSpot s;
    s.cell = a.cell;
    std::memcpy(s.pos, a.pos, sizeof(s.pos));
    s.yaw = a.rot[2];
    return s;
}

bool GameWorld::packageSpot(const RefState& a, const Package& p, OwnSpot& out) {
    if (p.locType == 3) {
        const auto it = ownSpot_.find(a.ref);
        if (it != ownSpot_.end()) out = it->second;
        else if (a.placed || !a.homeCell) out = ownSpot_[a.ref] = spotNow(a);  // lo ha creado la partida: donde apareció
        else {
            out.cell = a.homeCell;
            std::memcpy(out.pos, a.homePos, sizeof(out.pos));
            out.yaw = a.homeRot[2];
        }
        return true;
    }
    if (p.locType != 2 && !(p.locType < 0 && p.targetType < 0)) return false;
    out = startSpot_.try_emplace(a.ref, spotNow(a)).first->second;
    return true;
}

// Qué persistentes tienen algún paquete en cada interior o mundo (una vez por partida)
void GameWorld::indexActors() {
    actorsIndexed_ = true;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::unordered_map<uint32_t, std::vector<uint32_t>> packsOf;  // base -> paquetes
    auto packs = [&](uint32_t first) -> const std::vector<uint32_t>& {
        auto it = packsOf.find(first);
        if (it != packsOf.end()) return it->second;
        std::vector<uint32_t> v;
        uint32_t base = first;
        for (int depth = 0; base && depth < 16; ++depth) {
            const Record* b = esm_.byFormId(base);
            if (!b || !esm_.subRecords(*b, subs, scratch)) break;
            uint32_t tpl = 0;
            uint16_t fl = 0;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("PKID") && s.size >= 4) v.push_back(rd32(s.data));
                else if (s.type == fourcc("TPLT") && s.size >= 4) tpl = rd32(s.data);
                else if (s.type == fourcc("ACBS") && s.size >= 24) fl = uint16_t(s.data[22] | (s.data[23] << 8));
            }
            base = v.empty() && (fl & 0x20) ? tpl : 0;
        }
        return packsOf[first] = v;
    };
    auto spaceOfRecord = [&](const Record* r) -> uint32_t {
        const Record* c = r ? esm_.cellOf(*r) : nullptr;
        if (!c) return 0;
        uint32_t w = worldOfCell(c->formId);
        return w ? w : c->formId;
    };
    int n = 0;
    for (const Record& r : esm_.records()) {
        if ((r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) || !(r.flags & kPersistent)) continue;
        if (!esm_.subRecords(r, subs, scratch)) continue;
        uint32_t base = 0;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("NAME") && s.size >= 4) base = rd32(s.data);
        const std::vector<uint32_t>& list = packs(base);
        if (list.empty()) continue;
        ++n;
        if (std::any_of(list.begin(), list.end(), [&](uint32_t pid) { const Package* p = package(pid); return p && (p->flags & 0x1F8); }))
            keepers_.push_back(r.formId);
        std::set<uint32_t> places{spaceOfRecord(&r)};
        for (uint32_t pid : list) {
            const Package* p = package(pid);
            if (!p) continue;
            if (p->locType == 1) places.insert(p->locRef);
            uint32_t at = p->locType == 0 ? p->locRef : p->locType < 0 && p->targetType == 0 ? p->target : 0;
            if (at) places.insert(spaceOfRecord(esm_.byFormId(at)));
        }
        for (uint32_t s : places)
            if (s) actorsOf_[s].push_back(r.formId);
    }
    log("horarios: " + std::to_string(n) + " personajes con paquetes en " + std::to_string(actorsOf_.size()) + " sitios");
}

// Lo pone donde lo tendría su paquete a esta hora. true si lo ha movido.
bool GameWorld::settle(uint32_t id) {
    RefState* a = ref(id);
    if (!a || !a->actor || !a->enabled || id == QuestRuntime::kPlayerRef || (a->packages.empty() && !a->package)) return false;
    if (hooks_.combat->isDead(id) || hooks_.combat->isRestrained(id) || isUnconscious(id)) return false;
    // Como en los repasos: el viaje que tiene que llegar no se cambia. Hannibal, de camino a su monumento, lo dejaba al cruzarse
    // con él el jugador, porque lejos de la salida sus condiciones ya no se cumplen, y volvía a comer a casa
    evaluatePackage(id, true);
    a = ref(id);
    const Package* p = package(a->current);
    if (!p || a->packageDone) return false;
    // Al que le toca dormir aquí ya está en la cama, no yendo a ella. Los pacientes de la clínica de Megaton se quedan sin
    // sentido al cargarlos, antes de dar un paso, y pasaban la vida de pie al lado
    if (p->type == kSleep && !a->sittingOn)
        if (const uint32_t bed = bedFor(*a, *p)) {
            const int place = freePlace(bed, id);
            a = ref(id);
            if (place >= 0 && beginSit(*a, bed, place, true)) return false;
        }
    uint32_t cell = 0;
    float pos[3], radius = 0;
    if (!packagePlace(*a, *p, cell, pos, radius)) return false;
    const uint32_t world = worldOfCell(cell);
    const bool same = world ? a->world == world : a->cell == cell;
    if (same && flat(a->pos, pos) <= std::max(radius, 200.0f) && std::fabs(a->pos[2] - pos[2]) < 250) return false;
    const bool exact = p->type == kFind || p->type == kTravel || p->type == kEscort;
    if (!exact) {
        NavPoint q;
        if (nav().randomNear(navCells(world, cell, pos), pos, std::clamp(radius, 120.0f, 1200.0f),
                             id * 31u + uint32_t(hour()), q, 45))
            for (size_t i = 0; i < 3; ++i) pos[i] = q[i];
    }
    setCell(*a, cell);
    std::memcpy(a->pos, pos, sizeof(a->pos));
    releaseSeat(*a);
    settled_[id] = time_;
    a->arrivedAt = 0;
    stopWalking(id);
    return true;
}

// El jugador entra en un sitio: los persistentes que a esta hora tienen aquí su paquete vienen
void GameWorld::settleArrivals(uint32_t space) {
    if (restoring_ || inCharGen_ || !space) return;
    if (!actorsIndexed_) indexActors();
    auto it = actorsOf_.find(space);
    if (it == actorsOf_.end()) return;
    const std::vector<uint32_t> list = it->second;
    for (uint32_t id : list) {
        RefState* a = ref(id);
        if (a && !here(*a)) settle(id);
    }
}

// Lejos del jugador, quien viaja a otro sitio va de puerta en puerta, no de golpe: hay guiones que esperan verle pasar por
// los sitios de en medio (el collar de esclavo mira si ya ha entrado en Paradise Falls).
bool GameWorld::crossAway(uint32_t id) {
    RefState* a = ref(id);
    const Package* p = package(a->current);
    if (!p || hooks_.combat->isRestrained(id) || isUnconscious(id)) return false;
    // Quien va a hablar con otro que está donde el jugador entra por la puerta y sigue andando. Sin esto, si el jugador subía del
    // sótano antes que Janet, ella se quedaba abajo y los Rockwell no se separaban nunca (MQ04)
    if (p->type == kDialogue && p->locType != 0 && p->locType != 1 && chatPackage(p->id)) {
        const RefState* t = ref(p->target);
        const uint32_t door = t && t->enabled && here(*t) && !isDead(p->target) ? doorBetween(spaceOf(*a), spaceOf(*t), a->pos) : 0;
        if (!door || !ref(door)->teleport) return false;
        passDoor(id, door);
        return true;
    }
    if (p->type != kTravel && p->type != kEscort) return false;
    uint32_t cell = 0;
    float pos[3], radius = 0;
    if (!packagePlace(*a, *p, cell, pos, radius)) return false;
    const uint32_t world = worldOfCell(cell), goal = world ? world : cell;
    const uint32_t door = doorBetween(spaceOf(*a), goal, a->pos);
    const RefState* d = door ? ref(door) : nullptr;
    const RefState* o = d && d->teleport ? ref(d->teleport) : nullptr;
    if (!o || spaceOf(*o) == goal) return false;
    passDoor(id, door);
    return true;
}

// Los que tienen un paquete en marcha lejos del jugador: se les vuelve a mirar y, al cabo de un rato, han llegado
void GameWorld::runAway(float dt) {
    slowTimer_ += dt;
    if (slowTimer_ >= 1) {
        slowTimer_ = 0;
        setLeveledPlayerLevel(hooks_.actors->level(QuestRuntime::kPlayerRef));
        if (!inCharGen_) discoverMarkers();
    }
    awayTimer_ += dt;
    if (awayTimer_ < 5 || inCharGen_) return;
    const float passed = awayTimer_;
    awayTimer_ = 0;
    if (int(hour()) != keeperHour_) updateKeepers(false);
    const std::vector<uint32_t> list(away_.begin(), away_.end());
    for (uint32_t id : list) {
        RefState* a = ref(id);
        if (!a || here(*a) || !a->enabled || hooks_.combat->isDead(id)) {
            away_.erase(id);
            awayFor_.erase(id);
            continue;
        }
        const uint32_t before = a->current;
        evaluatePackage(id, true);
        a = ref(id);
        float& t = awayFor_[id];
        if (a->current != before) t = 0;
        t += passed;
        if (t < kAwaySeconds || a->packageDone || !a->current) continue;
        if (crossAway(id)) {  // va de camino: la siguiente puerta, enseguida
            t = kAwaySeconds;
            awayTimer_ = 4.5f;  // dentro de medio segundo: que los guiones le vean aquí, y poco más
            if (here(*ref(id))) addHere(id), syncView({id});  // pasa por donde está el jugador: de aquí sigue andando
            continue;
        }
        t = -120;  // ya está en su sitio: se le vuelve a mirar dentro de un rato
        const uint32_t cur = a->current;
        if (followsPlayer(id)) catchUp(id);
        else settle(id);
        a = ref(id);
        const Package* p = package(cur);
        if (p && a->current == cur && !a->packageDone && p->type == kPatrol && !p->repeats) patrolAway(id, *p);
        else if (p && a->current == cur && !a->packageDone && (p->type == kFind || p->type == kTravel || p->type == kEscort)) {
            log("  " + name(id) + " llega a su sitio (" + name(cur) + ")");
            packageArrived(id, *p);
        }
        a = ref(id);
        if (here(*a)) {  // ha llegado a donde está el jugador
            addHere(id);
            syncView({id});
        }
    }
}

void GameWorld::addHere(uint32_t id) {
    RefState* s = ref(id);
    if (!s || std::find(hereRefs_.begin(), hereRefs_.end(), id) != hereRefs_.end()) return;
    hereRefs_.push_back(id);
    if (s->script) scripted_.push_back(id);
    if (s->actor) actors_.push_back(id);
}

// ---------------------------------------------------------------- pasear y patrullar

const GameWorld::PatrolStop& GameWorld::patrolStop(uint32_t marker) {
    const auto [it, fresh] = patrolStops_.try_emplace(marker);
    PatrolStop& stop = it->second;
    const Record* r = fresh ? esm_.byFormId(marker) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || !esm_.subRecords(*r, subs, scratch)) return stop;
    size_t i = 0;
    while (i < subs.size() && subs[i].type != fourcc("XPRD")) ++i;
    for (; i < subs.size(); ++i) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("XPRD") && s.size >= 4) std::memcpy(&stop.wait, s.data, 4);
        else if (s.type == fourcc("INAM") && s.size >= 4 && rd32(s.data)) stop.idle = name(rd32(s.data));
        else if (s.type == fourcc("SCHR")) i = std::max(i, readScriptSubs(subs, i, stop.script) - 1);
        else if (s.type == fourcc("TNAM") && s.size >= 4) {
            stop.topic = rd32(s.data);
            break;
        }
    }
    return stop;
}

std::vector<uint32_t> GameWorld::patrolPath(const RefState& a, const Package& p, int& loop) {
    loop = -1;
    std::vector<uint32_t> path;
    uint32_t next = p.locType == 0 && p.locRef ? p.locRef : a.linkedRef;
    while (const RefState* m = next ? ref(next) : nullptr) {
        path.push_back(next);
        next = m->linkedRef;
        if (const auto it = std::find(path.begin(), path.end(), next); it != path.end()) {
            loop = int(it - path.begin());
            break;
        }
    }
    return path;
}

// Va de marcador en marcador por sus enlaces (XLKR). En cada uno se para lo que diga y hace lo suyo: un gesto, un guion,
// una frase (la visita que enseña Sierra). Al llegar al último, si la patrulla se repite vuelve sobre sus pasos, o al
// que enlace; si no, el paquete ha acabado.
bool GameWorld::patrol(RefState& a, const Package& p, float dt) {
    const uint32_t id = a.ref;
    int loop = -1;
    const std::vector<uint32_t> path = patrolPath(a, p, loop);
    if (path.empty()) return false;
    Roam& r = roam_[id];
    size_t at = size_t(std::find(path.begin(), path.end(), r.at) - path.begin());
    if (at == path.size()) {
        at = 0;
        r.at = path[0];
        r.there = r.back = false;
    }
    const PatrolStop& stop = patrolStop(r.at);
    RefState* m = ref(r.at);
    const float pace = p.flags & 0x2000 ? 230.0f : 85.0f;
    if (!r.there) {
        if (!sameSpace(*m, a)) {  // en otra zona: por la puerta que lleva allí
            const RefState* d = ref(doorBetween(spaceOf(a), spaceOf(*m), a.pos));
            if (!d || !d->teleport) return true;
            if (a.sittingOn) requestStand(a);
            else if (walkStep(a, d->pos, 60, pace, dt) <= 60) stopWalking(id), passDoor(id, d->ref);
            return true;
        }
        if (m->baseType == fourcc("FURN") && !spotsOf(m->base).empty()) {
            if (a.sittingOn && a.sittingOn != r.at) {
                requestStand(a);
                return true;
            }
            if (goSit(a, r.at, pace, dt, false) == SitGo::kGoing) return true;
        } else {
            if (a.sittingOn) {
                requestStand(a);
                return true;
            }
            if (m->baseType == fourcc("IDLM")) {
                bool there = false;
                if (!goSpot(a, *m, pace, dt, there)) return true;
                if (there) spotGesture(id, *m, r, 0);
            } else {
                const float reach = std::clamp(p.radius, 32.0f, 500.0f);
                const float left = walkStep(a, m->pos, reach, pace, dt);
                if (left > reach) {
                    auto w = walkers_.find(id);  // sin camino: al cabo de un poco, como si hubiera llegado
                    if (left < 1e8f || w == walkers_.end() || !w->second.planned || w->second.waited < 1) return true;
                } else if (m->baseType == fourcc("STAT")) {
                    a.rot[2] = m->rot[2];
                    view_.moveRef(id, a.pos, a.rot);
                }
                stopWalking(id);
            }
        }
        r.there = true;
        r.wait = stop.wait;
        // Sin espera propia, lo que dure su gesto (si se acaba)
        if (r.posing && r.wait <= 0 && r.idle < 1e6f) r.wait = r.idle;
        if (!stop.idle.empty()) r.idle = std::max(r.idle, gesture(id, stop.idle));
        rt_.runResultScript(stop.script, id, name(m->ref) + " (marcador de patrulla)");
        if (stop.topic) {
            const Because why(*this, "marcador de patrulla");
            say(id, 0, stop.topic);
        }
        return true;
    }
    r.wait -= dt;
    if (r.wait > 0 && r.posing) spotGesture(id, *m, r, dt);
    if (r.wait > 0 || std::any_of(talks_.begin(), talks_.end(), [&](const Talk& t) { return t.speaker == id; })) return true;
    if (!r.back && at + 1 < path.size()) ++at;
    else if (r.back && at > 0) --at;
    else if (!p.repeats) {
        dropSpot(id);
        roam_.erase(id);
        packageArrived(id, p);
        return true;
    } else if (!r.back && loop >= 0) at = size_t(loop);
    else if (path.size() > 1) {
        r.back = !r.back;
        at = r.back ? at - 1 : 1;
    } else {  // un solo marcador: se queda en él
        if (r.posing) spotGesture(id, *m, r, 0);
        return true;
    }
    dropSpot(id);
    r.at = path[at];
    r.there = false;
    return true;
}

void GameWorld::patrolAway(uint32_t id, const Package& p) {
    RefState* a = ref(id);
    int loop = -1;
    const std::vector<uint32_t> path = patrolPath(*a, p, loop);
    if (path.empty()) return;
    for (uint32_t m : path) rt_.runResultScript(patrolStop(m).script, id, name(m) + " (marcador de patrulla)");
    a = ref(id);
    if (const RefState* last = ref(path.back()); last && !here(*a)) {
        setCell(*a, last->cell);
        std::memcpy(a->pos, last->pos, sizeof(a->pos));
        releaseSeat(*a);
    }
    roam_.erase(id);
    log("  " + name(id) + " acaba su recorrido (" + name(p.id) + ")");
    packageArrived(id, p);
}

bool GameWorld::roam(RefState& a, const Package& p, float dt) {
    if (p.type == kPatrol) return patrol(a, p, dt);
    if (inCharGen_ || (p.type != kWander && p.type != kSandbox && p.type != kEat && p.type != kFlee)) return false;
    if (p.type == kFlee) return flee(a, p, dt);
    const uint32_t id = a.ref;
    uint32_t cell = a.cell;
    float c[3], radius = p.radius;
    if (!packagePlace(a, p, cell, c, radius)) {
        const bool nearHome = !a.placed && (a.world ? worldOfCell(a.homeCell) == a.world : a.homeCell == a.cell);
        std::memcpy(c, nearHome ? a.homePos : a.pos, sizeof(c));
    } else if (worldOfCell(cell) ? worldOfCell(cell) != a.world : cell != a.cell) {
        return false;  // está en otra parte: primero va (packageGoal)
    }
    // Un radio pequeño es a propósito: Leo, en el Brass Lantern, no sale de detrás de la barra
    const bool sandbox = p.type == kSandbox;
    if (sandbox && radius <= 0) radius = 6000;  // sin radio, el del original
    radius = sandbox ? std::min(radius, 1500.0f) : std::min(radius > 0 ? std::max(radius, 64.0f) : 250.0f, 1500.0f);
    if (p.type == kEat) return eatSeat(a, p, c, p.radius, roam_[id]);
    Roam& r = roam_[id];
    // Lejos de su sitio, primero vuelve; pero si ya iba a algún punto de dentro, el camino puede dar un rodeo por fuera
    if (!r.going && !r.there && flat(a.pos, c) > std::max(radius * 1.5f, 120.0f) && p.locType != 1) return false;
    if (r.there) {  // en un marcador de gestos
        const RefState* m = ref(r.at);
        if (m && m->enabled && (r.wait -= dt) > 0) {
            if (flat(a.pos, m->pos) <= kSpotReach + 2 && std::fabs(a.pos[2] - m->pos[2]) <= 110) {
                bool there = true;  // y de cara a donde mira el marcador, si algo lo ha girado
                if (std::fabs(std::remainder(m->rot[2] - a.rot[2], 6.2831853f)) > 0.1f && !inScene(id)) goSpot(a, *m, 85, dt, there);
                if (there) spotGesture(id, *m, r, dt);
                return true;
            }
            // Lo han movido: deja el gesto y vuelve, que el original lo mira a cada paso
            dropSpot(id);
            r.there = false;
            r.going = true;
            return true;
        }
        dropSpot(id);
        r.there = false;
        r.wait = 0;
    }
    if (!r.going) {
        stopWalking(id);
        r.wait -= dt;
        if (r.wait > 0) return true;
        if (!sandbox) {
            r.at = 0;
            if (!wanderPoint(a, c, radius, r)) return true;
        } else if (!pickSandbox(a, p, c, radius, r)) {
            return true;  // nada que hacer aquí: se queda como está
        }
        // El mueble al que iba al entrar en su zona ya no es para él: si no lo suelta, sigue pedido y nadie más se sienta
        if (!a.sittingOn && a.furnitureGoal != r.at) a.furnitureGoal = 0;
        if (a.sittingOn && a.sittingOn != r.at) requestStand(a);
        r.going = true;
    }
    if (const RefState* f = ref(r.at); f && f->baseType == fourcc("FURN")) {
        const SitGo go = goSit(a, r.at, 85, dt, true);
        if (go == SitGo::kGoing) return true;
        r.going = false;
        r.wait = go == SitGo::kDone ? 36.0f + float(std::rand() % 200) / 10 : 1.0f;
        if (go == SitGo::kNoSeat) r.at = 0;
        return true;
    }
    if (a.sittingOn) {  // aún se está levantando
        requestStand(a);
        return true;
    }
    if (RefState* m = ref(r.at); m && m->baseType == fourcc("IDLM")) {
        bool there = false;
        if (!goSpot(a, *m, 85, dt, there)) return true;
        r.going = false;
        r.there = there;
        // La mitad que en un mueble (fSandboxDurationMultIdleMarker 1,5; los muebles, 3)
        r.wait = there ? 18.0f + float(std::rand() % 100) / 10 : 1.0f;
        if (!there) r.at = 0;
        return true;
    }
    const float goal[3] = {r.goal[0], r.goal[1], r.goal[2]};
    const float left = walkStep(a, goal, 30, 85, dt);
    if (left > 30 && left < 1e8f) return true;
    if (left >= 1e8f) {  // aún sin camino, o el camino no llega: a otro sitio
        auto w = walkers_.find(id);
        if (w == walkers_.end() || !w->second.planned || w->second.waited < 1) return true;
    }
    r.going = false;
    r.wait = 6.0f + float(std::rand() % 200) / 10;
    stopWalking(id);
    return true;
}

// Comer, como el original: se sienta en un asiento libre de alrededor de su sitio (el suyo, si tiene; si no, uno cualquiera) y
// ahí sigue hasta que le toque otra cosa. Sin asiento, come de pie en el sitio. false: lo lleva packageGoal, que es quien va a
// la silla cuando el paquete dice cuál.
bool GameWorld::eatSeat(RefState& a, const Package& p, const float c[3], float radius, Roam& r) {
    const RefState* m = p.locType == 0 ? ref(p.locRef) : p.locType == 6 ? ref(a.linkedRef) : nullptr;
    if (a.creature || (m && m->baseType == fourcc("FURN") && radius <= 0)) return false;
    if (p.locType == 1) radius = 1e7f;  // toda la celda
    const auto good = [&](uint32_t f) {
        const RefState* o = ref(f);
        SeatSpot s;
        if (!o || !o->enabled || o->baseType != fourcc("FURN") || !sameSpace(*o, a) || (p.locType != 1 && flat(o->pos, c) > radius)) return false;
        if (a.sittingOn == f) return seatSpot(f, a.sitPlace, s) && s.seat();
        return !o->noSandbox && std::fabs(o->pos[2] - c[2]) < 200 && mayUse(a, f) && seatSpot(f, freePlace(f, a.ref), s) && s.seat() && reachable(a, f, s);
    };
    if (a.sittingOn) {
        if (good(a.sittingOn)) {
            r.at = a.sittingOn;
            return true;
        }
        requestStand(a);
        return true;
    }
    if (!r.at || !good(r.at)) {
        r.at = 0;
        if ((r.wait -= stepDt_) > 0) return false;
        std::vector<uint32_t> own, free;
        for (uint32_t f : hereRefs_) {
            if (!good(f)) continue;
            const uint32_t owner = refOwner(f);
            (owner && (owner == a.base || owner == a.ref) ? own : free).push_back(f);
        }
        const std::vector<uint32_t>& from = own.empty() ? free : own;
        if (from.empty()) {
            r.wait = 20;
            return false;
        }
        r.at = from[uint32_t(std::rand()) % from.size()];
    }
    if (goSit(a, r.at, p.flags & 0x2000 ? 230.0f : 85.0f, stepDt_, true) == SitGo::kNoSeat) r.at = 0, r.wait = 1;
    return true;
}

// Huir sin que se diga adónde: de quien huye, hasta tenerlo a la distancia del paquete. Iba hacia él, como a cualquier destino.
bool GameWorld::flee(RefState& a, const Package& p, float dt) {
    const RefState* t = p.locType < 0 && p.targetType == 0 && p.target ? ref(p.target) : nullptr;
    if (!t) return false;
    Roam& r = roam_[a.ref];
    if (!t->enabled || !sameSpace(*t, a) || (!r.going && flat(a.pos, t->pos) > std::max(p.targetDist, 256.0f))) {
        stopWalking(a.ref);
        return true;
    }
    if (a.sittingOn) {
        requestStand(a);
        return true;
    }
    if (!r.going) {
        // Lo más lejos de él, sin pasarle por delante
        float best = -1e18f;
        for (uint32_t i = 0; i < 12; ++i) {
            NavPoint q;
            if (!nav().randomNear(navCells(a.world, a.cell, a.pos), a.pos, 900, uint32_t(std::rand()), q)) break;
            const float away = flat(q.data(), t->pos), near = flat(q.data(), a.pos);
            const float score = away - 0.5f * std::max(0.0f, near - away);
            if (score > best) best = score, r.going = true, std::copy(q.begin(), q.end(), r.goal);
        }
        if (!r.going) return true;
    }
    const float goal[3] = {r.goal[0], r.goal[1], r.goal[2]};
    const float left = walkStep(a, goal, 40, p.flags & 0x2000 ? 230.0f : 85.0f, dt);
    if (left <= 40) r.going = false;
    else if (left >= 1e8f)
        if (const auto w = walkers_.find(a.ref); w != walkers_.end() && w->second.planned && w->second.waited > 1) r.going = false, stopWalking(a.ref);
    return true;
}

// Un punto cualquiera de la malla de alrededor. false: no hay malla
bool GameWorld::wanderPoint(RefState& a, const float c[3], float radius, Roam& r) {
    NavPoint q;
    const float wade = hooks_.combat->wade(a.ref);
    if (!nav().randomNear(navCells(a.world, a.cell, c), c, radius, uint32_t(std::rand()), q, wade > 0 ? wade : 1e30f)) {
        if (!a.sittingOn) a.furnitureGoal = 0;
        r.wait = 30;
        return false;
    }
    for (size_t i = 0; i < 3; ++i) r.goal[i] = q[i];
    return true;
}

// La cama de quien duerme: la que dice su paquete o, si solo dice un sitio (la casa común de Megaton), una libre de allí. Como
// el original, la suya si la tiene; si no, cualquiera que pueda usar.
uint32_t GameWorld::bedFor(RefState& a, const Package& p) {
    auto bed = [&](uint32_t id, bool any) {
        const RefState* f = ref(id);
        SeatSpot s;
        if (!f || !f->enabled || f->baseType != fourcc("FURN") || !sameSpace(*f, a)) return false;
        if (a.sittingOn == id || a.furnitureGoal == id) return seatSpot(id, a.sittingOn ? a.sitPlace : a.goalPlace, s) && s.bed();
        return seatSpot(id, freePlace(id, a.ref), s) && s.bed() && (!any || (mayUse(a, id) && reachable(a, id, s)));
    };
    if (a.creature) return 0;
    const RefState* m = p.locType == 0 ? ref(p.locRef) : p.locType == 6 ? ref(a.linkedRef) : nullptr;
    OwnSpot own0;
    const bool spot = !m && packageSpot(a, p, own0);
    if (m && m->baseType == fourcc("FURN")) return bed(m->ref, false) ? m->ref : 0;
    if (const uint32_t now = a.sittingOn ? a.sittingOn : a.furnitureGoal; now && bed(now, true)) return now;  // la que ya tiene
    if (m ? !sameSpace(*m, a) : p.locType == 1 ? p.locRef != a.cell : !spot || (a.world ? worldOfCell(own0.cell) != a.world : own0.cell != a.cell)) return 0;
    const float* c = m ? m->pos : own0.pos;
    const float radius = p.radius > 0 ? p.radius : 6000;
    std::vector<uint32_t> own, free;
    for (uint32_t id : hereRefs_) {
        const RefState* f = ref(id);
        if (!f || f->baseType != fourcc("FURN") || f->noSandbox) continue;
        if (p.locType != 1 && std::hypot(f->pos[0] - c[0], f->pos[1] - c[1], f->pos[2] - c[2]) > radius) continue;
        if (!bed(id, true)) continue;
        const uint32_t owner = refOwner(id);
        (owner && (owner == a.base || owner == a.ref) ? own : free).push_back(id);
    }
    const std::vector<uint32_t>& from = own.empty() ? free : own;
    return from.empty() ? 0 : from[uint32_t(std::rand()) % from.size()];
}

// Lo que tiene dueño es solo para él, o para los de su facción
bool GameWorld::mayUse(const RefState& a, uint32_t thing) {
    const uint32_t owner = refOwner(thing);
    if (!owner || owner == a.base || owner == a.ref) return true;
    const Record* rec = esm_.byFormId(owner);
    return rec && rec->type == fourcc("FACT") && factionRank(a.ref, owner) >= 0;
}

// Qué hace ahora en su sandbox, como en el original: cada cosa libre de dentro de su radio es una opción (muebles,
// marcadores de gestos, pasear), si el paquete la deja; cuanto más hace que no hace algo de una clase, más pesa. Comer,
// dormir y charlar, que aquí van por otros paquetes, no entran.
bool GameWorld::pickSandbox(RefState& a, const Package& p, const float c[3], float radius, Roam& r) {
    struct Choice { int kind; uint32_t at; };
    std::vector<Choice> all;
    const uint32_t now = a.sittingOn ? a.sittingOn : r.last;
    for (uint32_t f : hereRefs_) {
        const RefState* o = ref(f);
        // El radio cuenta también la altura: el centro de Gob está bajo el suelo para dejarle solo lo de detrás de la barra, y
        // no los taburetes de los clientes
        if (!o || f == now || !o->enabled || o->noSandbox || std::hypot(o->pos[0] - c[0], o->pos[1] - c[1], o->pos[2] - c[2]) > radius) continue;
        // Los niños, solo lo que dice que es también para ellos
        if (const Record* base = a.child ? esm_.byFormId(o->base) : nullptr; base && !(base->flags & 0x20000000)) continue;
        if (o->baseType == fourcc("FURN") && !a.creature && !(p.cannot & kNoFurniture)) {
            SeatSpot s;  // las camas no: para dormir hay otro paquete
            if (mayUse(a, f) && seatSpot(f, freePlace(f, a.ref), s) && !s.bed() && reachable(a, f, s)) all.push_back({0, f});
        } else if (o->baseType == fourcc("IDLM") && !(p.cannot & kNoIdleMarkers)) {
            const std::vector<uint32_t>& idles = idleSpot(o->base).idles;
            const bool taken = std::any_of(actors_.begin(), actors_.end(), [&](uint32_t id) {
                const auto it = id == a.ref ? roam_.end() : roam_.find(id);
                return it != roam_.end() && it->second.at == f && (it->second.going || it->second.there);
            });
            if (!taken && mayUse(a, f) && std::any_of(idles.begin(), idles.end(), [&](uint32_t i) { return idleAllowed(i, a.ref); }))
                all.push_back({1, f});
        }
    }
    if (!(p.cannot & kNoWander)) all.push_back({2, 0});
    int total = 0;
    for (const Choice& o : all) total += r.since[o.kind];
    if (!total) {
        // Solo tiene el sitio en el que está. El original no lo repite hasta pasado un rato (cuánto, no está en el ESM): sin
        // esto, Carol dejaba los gestos de su mostrador para siempre
        r.wait = a.sittingOn ? 30.0f : 10.0f;
        r.last = 0;
        return false;
    }
    int at = std::rand() % total;
    size_t k = 0;
    while (at >= r.since[all[k].kind]) at -= r.since[all[k++].kind];
    for (int& s : r.since) ++s;
    r.since[all[k].kind] = 1;
    r.at = r.last = all[k].at;
    return all[k].kind != 2 || wanderPoint(a, c, radius, r);
}

// ---------------------------------------------------------------- marcadores de gestos (IDLM)

const GameWorld::IdleSpot& GameWorld::idleSpot(uint32_t base) {
    const auto [it, fresh] = idleSpots_.try_emplace(base);
    const Record* r = fresh ? esm_.byFormId(base) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("IDLF") && s.size >= 1) it->second.flags = s.data[0];
            else if (s.type == fourcc("IDLA"))
                for (size_t k = 0; k + 4 <= s.size; k += 4)
                    if (const uint32_t idle = rd32(s.data + k)) it->second.idles.push_back(idle);
        }
    return it->second;
}

bool GameWorld::idleAllowed(uint32_t idle, uint32_t who, bool* endless) {
    if (endless) *endless = false;
    const uint32_t first = idle;
    for (int depth = 0; idle && depth < 16; ++depth) {
        const auto [it, fresh] = idleNodes_.try_emplace(idle);
        IdleNode& n = it->second;
        const Record* r = fresh ? esm_.byFormId(idle) : nullptr;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (r && r->type == fourcc("IDLE") && esm_.subRecords(*r, subs, scratch)) {
            std::vector<Condition> group;
            for (const SubRecord& s : subs) {
                Condition c;
                if (s.type == fourcc("ANAM") && s.size >= 4) n.parent = rd32(s.data);
                else if (s.type == fourcc("DATA") && s.size >= 3) n.endless = s.data[2] == 255;
                else if (s.type == fourcc("CTDA") && readCondition(s, c)) {
                    group.push_back(c);
                    if (!(c.flags & 1)) n.groups.push_back(std::move(group)), group.clear();
                }
            }
            if (!group.empty()) n.groups.push_back(std::move(group));
        }
        for (const std::vector<Condition>& g : n.groups)
            if (!evalConditions(g, who, 0, rt_)) return false;
        if (endless && idle == first) *endless = n.endless;
        idle = n.parent;
    }
    return true;
}

// Va al marcador y mira hacia donde mira él. true: ya está (there), o no hay por dónde llegar
bool GameWorld::goSpot(RefState& a, const RefState& m, float speed, float dt, bool& there) {
    const uint32_t id = a.ref;
    there = false;
    if (flat(a.pos, m.pos) > kSpotReach || std::fabs(a.pos[2] - m.pos[2]) > 110) {
        const float left = walkStep(a, m.pos, kSpotReach, speed, dt);
        if (left > kSpotReach) {
            const auto w = walkers_.find(id);
            if (left < 1e8f || w == walkers_.end() || !w->second.planned || w->second.waited < 1) return false;
            stopWalking(id);
            return true;
        }
    }
    // Parado, pero sin olvidar el camino hasta acabar de girarse: la malla puede terminar un poco antes del marcador
    if (const auto w = walkers_.find(id); w != walkers_.end() && w->second.speed > 0) hooks_.combat->walking(id, w->second.speed = 0);
    const float turn = std::remainder(m.rot[2] - a.rot[2], 6.2831853f);
    if (std::fabs(turn) > 0.1f) {
        a.rot[2] += std::clamp(turn, -6.0f * dt, 6.0f * dt);
        view_.moveRef(id, a.pos, a.rot);
        return false;
    }
    stopWalking(id);
    there = true;
    return true;
}

// Un gesto detrás de otro mientras siga en el marcador
bool GameWorld::spotGesture(uint32_t id, const RefState& marker, Roam& r, float dt) {
    if (barTalk_ == id) return true;
    for (const Talk& t : talks_)
        if (t.speaker == id || t.target == id) {  // en mitad de una frase, no; luego vuelve a lo suyo
            if (r.idle > 1e6f) r.idle = 0;
            return true;
        }
    if ((r.idle -= dt) > 0) return true;
    const IdleSpot& spot = idleSpot(marker.base);
    std::vector<uint32_t> can;
    for (uint32_t i : spot.idles)
        if (idleAllowed(i, id)) can.push_back(i);
    if (can.empty()) {
        r.idle = 1e9f;
        return false;
    }
    r.nth = spot.flags & 1 ? (r.nth + 1) % int(can.size()) : std::rand() % int(can.size());
    const uint32_t idle = can[size_t(r.nth)];
    bool endless = false;
    idleAllowed(idle, id, &endless);
    const float d = gesture(id, name(idle));
    r.posing = r.posing || d > 0;
    r.idle = d <= 0 ? 5.0f : endless ? 1e9f : d + 0.1f;
    return true;
}

void GameWorld::dropSpot(uint32_t id) {
    const auto it = roam_.find(id);
    if (it == roam_.end()) return;
    if (it->second.posing) gesture(id, "");
    it->second.posing = false;
    it->second.idle = 0;
    it->second.nth = -1;
}

// ---------------------------------------------------------------- compañeros

std::vector<uint32_t> GameWorld::followers() {
    std::vector<uint32_t> out;
    if (inCharGen_) return out;
    for (uint32_t id : actors_) {
        RefState* a = ref(id);
        if (!a || !a->enabled || !here(*a) || hooks_.combat->isDead(id) || isUnconscious(id)) continue;
        const Package* p = package(a->current);
        if (!p || (p->type != kFollow && p->type != kAccompany) || p->target != QuestRuntime::kPlayerRef) continue;
        if (flat(a->pos, player().pos) < kFollowReach) out.push_back(id);
    }
    return out;
}

void GameWorld::bringFollowers(const std::vector<uint32_t>& who) {
    const RefState& pl = player();
    int n = 0;
    for (uint32_t id : who) {
        RefState* a = ref(id);
        if (!a) continue;
        releaseSeat(*a);
        setCell(*a, pl.cell);
        // Detrás del jugador, sobre la malla si la hay
        const float yaw = pl.rot[2] + 3.14159f + (n % 2 ? 0.6f : -0.6f) * float((n + 1) / 2);
        ++n;
        float at[3] = {pl.pos[0] + std::sin(yaw) * 90, pl.pos[1] + std::cos(yaw) * 90, pl.pos[2]};
        if (NavWorld::Spot s = nav().locate(navCells(pl.world, pl.cell, at), at, 200))
            for (size_t i = 0; i < 3; ++i) at[i] = s.p[i];
        std::memcpy(a->pos, at, sizeof(a->pos));
        a->rot[2] = pl.rot[2];
        a->arrivedAt = 0;
        stopWalking(id);
        log("  " + name(id) + " va con el jugador");
    }
}

// Uno que sigue al jugador y se quedó en otra zona: acaba alcanzándolo. Entra por la puerta que las une; sin ella (los
// dos en el mismo mundo exterior, o demasiado lejos), detrás del jugador
void GameWorld::catchUp(uint32_t id) {
    RefState* a = ref(id);
    if (!a || hooks_.combat->isRestrained(id) || isUnconscious(id)) return;
    const uint32_t from = spaceOf(player()), to = spaceOf(*a);
    bringFollowers({id});
    const RefState* d = from != to ? ref(doorBetween(from, to, player().pos)) : nullptr;
    const RefState* o = d && d->teleport ? ref(d->teleport) : nullptr;
    if (!o || !o->teleport) return;
    a = ref(id);
    for (int i = 0; i < 3; ++i) a->pos[i] = o->teleportPos[i];
    a->rot[2] = o->teleportPos[5];
}

// ---------------------------------------------------------------- restablecer celdas

// Zona de encuentro (ECZN) de la celda o, si no tiene, del mundo
uint32_t GameWorld::zoneOf(const RefState& s) {
    auto xezn = [&](uint32_t id) -> uint32_t {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (const Record* r = id ? esm_.byFormId(id) : nullptr; r && esm_.subRecords(*r, subs, scratch))
            for (const SubRecord& x : subs)
                if (x.type == fourcc("XEZN") && x.size >= 4) return rd32(x.data);
        return 0;
    };
    const uint32_t z = xezn(cellOf(s));
    return z || !s.world ? z : xezn(s.world);
}

// Las celdas de estas referencias se restablecen si hace tiempo que se dejaron y su zona lo permite
void GameWorld::maybeReset(const std::vector<uint32_t>& refs) {
    const double hours = hooks_.actors->gameSetting("iHoursToRespawnCell", 72);
    std::map<uint32_t, bool> due;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    int n = 0;
    for (uint32_t id : refs) {
        RefState* s = ref(id);
        if (!s || s->placed) continue;
        auto left = x_.cellLeft.find(s->homeCell);
        if (left == x_.cellLeft.end() || (daysPassed() - left->second) * 24 < hours) continue;
        auto d = due.find(s->homeCell);
        if (d == due.end()) {
            bool ok = true;
            if (const uint32_t z = zoneOf(*s)) {
                if (const Record* r = esm_.byFormId(z); r && esm_.subRecords(*r, subs, scratch))
                    for (const SubRecord& x : subs)
                        if (x.type == fourcc("DATA") && x.size >= 7) ok = !(x.data[6] & 1);  // "nunca se restablece"
                if (auto o = x_.zoneRespawns.find(z); o != x_.zoneRespawns.end()) ok = o->second;
            }
            d = due.emplace(s->homeCell, ok).first;
        }
        const Record* b = d->second ? esm_.byFormId(s->base) : nullptr;
        if (!b || !esm_.subRecords(*b, subs, scratch)) continue;
        uint32_t flags = 0;
        const uint32_t where = s->actor ? fourcc("ACBS") : fourcc("DATA");
        for (const SubRecord& x : subs)
            if (x.type == where && x.size >= 1) flags = x.data[0];
        if (s->actor && (flags & 0x8) && hooks_.combat->isDead(id)) {  // reaparece
            respawn(id);
            ++n;
        } else if (b->type == fourcc("CONT") && (flags & 2)) {
            hooks_.actors->forget(id);
            ++n;
        }
    }
    for (const auto& [c, ok] : due) x_.cellLeft.erase(c);
    if (n) log("  celda restablecida: " + std::to_string(n) + " personajes y contenedores");
}

void GameWorld::respawn(uint32_t id) {
    RefState* s = ref(id);
    if (!s) return;
    hooks_.combat->resurrect(id);
    if (s->bornDead) hooks_.combat->risen.erase(id), hooks_.combat->markBornDead(id);
    hooks_.actors->forget(id);
    releaseSeat(*s);
    forgetSpawn(id);
    ownSpot_.erase(id), startSpot_.erase(id);
    setCell(*s, s->homeCell);
    std::memcpy(s->pos, s->homePos, sizeof(s->pos));
    std::memcpy(s->rot, s->homeRot, sizeof(s->rot));
    s->current = s->package = s->arrivedAt = 0;
    s->packageDone = false;
    fillBase(*s);
}

// ---------------------------------------------------------------- objetos, contenedores y cadáveres

bool GameWorld::isItem(uint32_t id) {
    RefState* s = ref(id);
    return s && !s->actor && ItemDb::isItemType(s->baseType);
}

bool GameWorld::isMine(uint32_t id) {
    const RefState* s = ref(id);
    return s && s->baseType == fourcc("PROJ") && mineItem(s->base) != 0;
}

uint32_t GameWorld::mineItem(uint32_t projectile) {
    const auto [it, fresh] = mineItem_.try_emplace(projectile, 0);
    if (fresh) it->second = mineWeaponOf(esm_, projectile);
    return it->second;
}

bool GameWorld::disarm(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled) return false;
    const uint32_t item = mineItem(s->base);
    const bool own = s->placed;
    log("  el jugador " + std::string(own ? "recoge su mina " : "desactiva ") + name(item));
    hooks_.actors->addItem(QuestRuntime::kPlayerRef, item, 1, false);
    if (!own) {
        hooks_.actors->modMiscStat(kMinesDisarmed, 1);
        hooks_.actors->rewardXP(int(gameSetting("iMineDisarmExperience", 5)));
    }
    setEnabled(id, false);
    return true;
}

void GameWorld::mineGone(uint32_t id) {
    if (!visiting_ && isMine(id)) setEnabled(id, false);
}

uint32_t GameWorld::mineLaid(uint32_t weapon, const float pos[3]) {
    WeaponStats w;
    if (visiting_ || !readWeapon(esm_, weapon, w) || mineItem(w.projectileId) != weapon) return 0;
    RefState s;
    s.ref = nextPlaced_++;
    s.base = w.projectileId;
    s.placed = true;
    setCell(s, player().cell);
    std::memcpy(s.pos, pos, sizeof(s.pos));
    fillBase(s);
    const RefState& r = refs_.emplace(s.ref, std::move(s)).first->second;
    addHere(r.ref);  // la pinta el combate; al volver a cargar el sitio, como una más
    return r.ref;
}

bool GameWorld::isContainer(uint32_t id) {
    RefState* s = ref(id);
    return s && s->baseType == fourcc("CONT");
}

std::string GameWorld::refName(uint32_t id) {
    if (auto it = x_.names.find(id); it != x_.names.end()) return it->second;
    RefState* s = ref(id);
    if (!s) return {};
    if (auto it = x_.names.find(s->base); it != x_.names.end()) return it->second;
    return s->name;
}

bool GameWorld::take(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled) return false;
    uint32_t base = 0;
    int n = 1;
    float condition = 1;
    if (!lying(id, base, n, condition)) return false;
    log("  el jugador coge " + name(base) + (n > 1 ? " x" + std::to_string(n) : ""));
    const bool first = hooks_.actors->itemCount(QuestRuntime::kPlayerRef, base) == 0;
    hooks_.actors->addItem(QuestRuntime::kPlayerRef, base, n, false);
    if (first) hooks_.actors->setItemCondition(QuestRuntime::kPlayerRef, base, condition);
    liftUp(id);
    return true;
}

uint32_t GameWorld::scriptOf(uint32_t base) {
    auto it = scriptOf_.find(base);
    if (it != scriptOf_.end()) return it->second;
    uint32_t script = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(base); r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("SCRI") && s.size >= 4) script = rd32(s.data);
    return scriptOf_[base] = script;
}

uint32_t GameWorld::carriedRef(uint32_t owner, uint32_t item, bool make) {
    auto it = x_.carried.find({owner, item});
    if (it != x_.carried.end() || !make) return it != x_.carried.end() ? it->second : 0;
    RefState s;
    s.ref = nextPlaced_++;
    s.base = item;
    s.placed = true;
    s.enabled = s.selfEnabled = false;
    fillBase(s);
    const uint32_t id = s.ref;
    refs_.emplace(id, std::move(s));
    return x_.carried[{owner, item}] = id;
}

void GameWorld::itemEvent(uint32_t owner, uint32_t item, ItemEvent what) {
    const uint32_t script = scriptOf(item);
    if (!script || restoring_) return;
    rt_.runObjectScript(carriedRef(owner, item, true), script, uint16_t(what), owner);
}

void GameWorld::runCarried() {
    std::vector<std::pair<uint32_t, uint32_t>> run;
    for (const auto& [k, id] : x_.carried)
        if (k.first == QuestRuntime::kPlayerRef && rt_.scriptHasBlock(scriptOf(k.second), 0) &&
            hooks_.actors->itemCount(k.first, k.second) > 0)
            run.push_back({id, scriptOf(k.second)});
    for (const auto& [id, script] : run) rt_.runObjectScript(id, script, 0);
}

// Holocinta: habla su NPC (NOTE SNAM) con el tema TNAM, desde donde está el jugador. Las frases llevan guiones.
void GameWorld::notePlayed(uint32_t note) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm_.byFormId(note);
    if (!r || !esm_.subRecords(*r, subs, scratch)) return;
    uint32_t topic = 0, who = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("TNAM") && s.size == 4) topic = rd32(s.data);
        else if (s.type == fourcc("SNAM") && s.size >= 4) who = rd32(s.data);
    }
    if (!topic || !who) return;
    stopNote();  // la de antes se calla
    RefState s;
    s.ref = voiceRef_ = nextPlaced_++;
    s.base = who;
    s.placed = true;
    fillBase(s);
    s.actor = false;  // solo es una voz: ni anda ni se le puede hablar
    setCell(s, player().cell);
    std::memcpy(s.pos, player().pos, sizeof(s.pos));
    refs_.emplace(s.ref, std::move(s));
    log("  suena " + name(note));
    noteNow_ = note;
    if (!say(voiceRef_, QuestRuntime::kPlayerRef, topic)) voiceRef_ = 0;
}

void GameWorld::stopNote() {
    if (!voiceRef_) return;
    talks_.erase(std::remove_if(talks_.begin(), talks_.end(), [&](const Talk& t) { return t.speaker == voiceRef_; }),
                 talks_.end());
    SpeechLine l;
    l.voiceSuffix = noteSuffix_;
    view_.hush(l);
    if (RefState* s = ref(voiceRef_)) s->enabled = false;
    voiceRef_ = 0;
}

int GameWorld::lockLevel(uint32_t id) {
    RefState* s = ref(lockRef(id));
    return s && s->locked ? std::max<int>(1, s->lockDiff) : 0;
}

void GameWorld::unlock(uint32_t id) {
    id = lockRef(id);
    RefState* s = ref(id);
    if (!s || !s->locked) return;
    s->locked = false;
    x_.pickedLocks.insert(id);
    tellLock(id);
    log("  " + name(id) + ": cerradura abierta");
}

// Algo cerrado que el jugador intenta abrir: con su llave; si no, a forzarla. true si ya está abierto.
bool GameWorld::tryLock(uint32_t id) {
    id = lockRef(id);
    RefState* s = ref(id);
    if (!s || !s->locked) return true;
    if (s->lockKey && hooks_.actors->itemCount(QuestRuntime::kPlayerRef, s->lockKey) > 0) {
        log("  " + name(id) + ": el jugador la abre con " + name(s->lockKey));
        s->locked = false;
        tellLock(id);
        return true;
    }
    if (guestActs_) return false;  // el menú, si acaso, en las gafas del invitado
    log("  " + name(id) + " está cerrada con llave");
    if (s->lockDiff < 255 && !hookMenu_) {
        // Forzar: si el enchufe no tiene ese menú, solo el aviso
        hookMenu_ = true;
        if (hooks_.character->open(GameMenu::kLockpick, int(id), [this] { hookMenu_ = false; })) return false;
        hookMenu_ = false;
    }
    MessageBox m;
    m.kind = MessageBox::kNotification;
    m.title = s->lockDiff >= 255 ? "Requires a key" : "Locked";
    openMenu(m);
    return false;
}

bool GameWorld::loot(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled) return false;
    if (!tryLock(id)) return true;
    openHookMenu(GameMenu::kContainer, int(id), refName(id), "");
    return true;
}

// Contenedor con lo que vende: el que le ha puesto un guion o el de su referencia (XMRC)
uint32_t GameWorld::merchantBox(uint32_t merchant) {
    if (auto it = x_.merchantBox.find(merchant); it != x_.merchantBox.end()) return it->second;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(merchant); r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& x : subs)
            if (x.type == fourcc("XMRC") && x.size >= 4) return rd32(x.data);
    return 0;
}

// ---------------------------------------------------------------- mapa y viajes

// Marcador (REFR con XMRK): FULL nombre, FNAM banderas (1 visible, 2 se puede viajar), TNAM tipo de dibujo
void GameWorld::readMarker(uint32_t id, MapMarker& m) {
    m = {};
    m.ref = id;
    int flags = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm_.byFormId(id);
    if (!r || !esm_.subRecords(*r, subs, scratch)) return;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("FULL")) m.name = textOf(std::string(reinterpret_cast<const char*>(s.data), s.size));
        else if (s.type == fourcc("FNAM") && s.size >= 1) flags = s.data[0];
        else if (s.type == fourcc("TNAM") && s.size >= 1) m.type = s.data[0];
    }
    if (RefState* p = ref(id)) std::memcpy(m.pos, p->pos, sizeof(m.pos));
    auto it = x_.mapMarkers.find(id);
    m.state = it != x_.mapMarkers.end() ? it->second : (flags & 2) ? 2 : (flags & 1) ? 1 : 0;
}

std::vector<GameWorld::MapMarker> GameWorld::mapMarkers(bool hidden) {
    std::vector<MapMarker> out;
    if (markersOf_.empty()) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm_.records()) {
            if (r.type != fourcc("REFR") || !(r.flags & kPersistent)) continue;
            const uint32_t w = esm_.worldOf(r);
            if (!w || !esm_.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("NAME") && s.size >= 4) {
                    if (rd32(s.data) == kMapMarkerBase) markersOf_[w].push_back(r.formId);
                    break;
                }
        }
    }
    // El mapa del mundo donde está (el del Yermo, si es un interior) y los sitios de todos los mundos que salen en él
    const uint32_t root = mapWorld();
    for (const auto& [w, ids] : markersOf_) {
        if (mapSpace(w).root != root) continue;
        for (uint32_t id : ids) {
            MapMarker m;
            if (RefState* s = ref(id); !s || (!s->enabled && !hidden)) continue;
            readMarker(id, m);
            onMap(w, m.pos);
            if (m.state || hidden) out.push_back(m);
        }
    }
    return out;
}

std::vector<GameWorld::MapMarker> GameWorld::landmarks(float reach) {
    std::vector<MapMarker> out;
    if (!player().world) return out;
    if (markersOf_.empty()) mapMarkers();
    auto it = markersOf_.find(player().world);
    if (it == markersOf_.end()) return out;
    for (uint32_t id : it->second) {
        const RefState* s = ref(id);
        if (!s || !s->enabled) continue;
        const float d[3] = {s->pos[0] - player().pos[0], s->pos[1] - player().pos[1], s->pos[2] - player().pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > reach * reach) continue;
        out.emplace_back();
        readMarker(id, out.back());
    }
    return out;
}

float GameWorld::cellNorth() {
    if (player().world) return 0;
    const uint32_t cell = cellOf(player());
    if (cell == northCell_) return north_;
    northCell_ = cell, north_ = 0;
    const Record* c = esm_.byFormId(cell);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (c)
        for (const Record* r : esm_.cellChildren(*c)) {
            if (r->type != fourcc("REFR") || !esm_.subRecords(*r, subs, scratch)) continue;
            uint32_t base = 0;
            float turn = 0;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("NAME") && s.size >= 4) base = rd32(s.data);
                else if (s.type == fourcc("DATA") && s.size >= 24) turn = rdf(s.data + 20);
            }
            if (base == kNorthMarkerBase) {
                north_ = turn;
                break;
            }
        }
    return north_;
}

// Las ciudades y las calles de Washington son mundos aparte que usan el mapa del Yermo: WNAM dice de quién cuelgan, PNAM
// si toman su mapa, y mapFit cómo caen en él. El del propio mapa lo pone quien lo pinta (mapFrame): aquí se descuenta
const GameWorld::MapSpace& GameWorld::mapSpace(uint32_t world) {
    if (auto it = mapSpaces_.find(world); it != mapSpaces_.end()) return it->second;
    MapSpace m;
    m.root = world;
    uint32_t parent = 0;
    int use = 0;
    const Record* r = world ? esm_.byFormId(world) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("WNAM") && s.size >= 4) parent = rd32(s.data);
            else if (s.type == fourcc("PNAM") && s.size >= 1) use = s.data[0];
        }
    if (parent && parent != world && (use & 4)) {
        m.root = parent;
        const MapFit mine = mapFit(subs);
        MapFit its;
        if (const Record* p = esm_.byFormId(parent); p && esm_.subRecords(*p, subs, scratch)) its = mapFit(subs);
        m.scale = mine.scale / its.scale, m.x = (mine.x - its.x) / its.scale, m.y = (mine.y - its.y) / its.scale;
    }
    return mapSpaces_[world] = m;
}

void GameWorld::onMap(uint32_t world, float pos[3]) {
    const MapSpace& m = mapSpace(world);
    pos[0] = pos[0] * m.scale + m.x, pos[1] = pos[1] * m.scale + m.y;
}

// Al pasar cerca de un marcador, se descubre
void GameWorld::discoverMarkers() {
    if (!player().world) return;
    if (markersOf_.empty()) mapMarkers();
    auto it = markersOf_.find(player().world);
    if (it == markersOf_.end()) return;
    for (uint32_t id : it->second) {
        if (auto st = x_.mapMarkers.find(id); st != x_.mapMarkers.end() && st->second == 2) continue;
        RefState* s = ref(id);
        if (!s || !s->enabled || flat(s->pos, player().pos) > kDiscover) continue;
        MapMarker m;
        readMarker(id, m);
        if (m.state == 2) continue;
        x_.mapMarkers[id] = 2;
        MessageBox b;
        b.kind = MessageBox::kNotification;
        b.title = "You've discovered";
        b.text = m.name;
        openMenu(b);
        hooks_.actors->rewardXP(int(hooks_.actors->gameSetting("iXPRewardDiscoverMapMarker", 10)));
    }
}

bool GameWorld::canWait(std::string* why, bool young) {
    auto no = [&](const char* s) {
        if (why) *why = s;
        return false;
    };
    if (visiting_) return no("You cannot do that in your friend's game");
    if ((menuOpen() && !hookMenu_) || conversation_) return no("You cannot do that right now");
    if (inCharGen_ && !young) return no("You cannot do that yet");
    // Cerca: a 3000 unidades fuera y 2000 dentro. Sin mirar la distancia, uno que seguía buscando al jugador a más de cien metros
    // no dejaba ni esperar ni viajar
    const double near = player().world ? gameSetting("fHostileActorExteriorDistance", 3000) : gameSetting("fHostileActorInteriorDistance", 2000);
    for (uint32_t id : actors_) {
        if (!hooks_.combat->isInCombat(id) || hooks_.combat->combatTarget(id) != QuestRuntime::kPlayerRef) continue;
        const RefState* s = ref(id);
        if (!s || !s->enabled || isDead(id)) continue;
        const double away = std::hypot(s->pos[0] - player().pos[0], s->pos[1] - player().pos[1], s->pos[2] - player().pos[2]);
        if (why) log("  esperar o viajar: " + name(id) + " va a por el jugador, a " + std::to_string(int(away)) + (away > near ? " (lejos: no cuenta)" : ""));
        if (away <= near) return no("You cannot wait when enemies are nearby.");  // sNoWaitHostilActorsNear
    }
    return true;
}

bool GameWorld::canFastTravel(std::string* why) {
    if (!canWait(why)) {
        if (why && why->find("enemies") != std::string::npos) *why = "You cannot fast travel when enemies are nearby.";
        return false;
    }
    auto no = [&](const char* s) {
        if (why) *why = s;
        return false;
    };
    if (!x_.canTravel || !controls_) {
        if (why) log(std::string("  viajar: ") + (x_.canTravel ? "sin controles" : "lo tiene apagado un guion"));
        return no("You cannot fast travel right now");
    }
    if (!player().world) return no("You cannot fast travel from inside");
    return true;
}

// A la partida de un amigo se puede ir también desde un interior: no se anda, se cambia de partida
bool GameWorld::canVisit(std::string* why, bool young) {
    if (!canWait(why, young)) {
        if (why && why->find("enemies") != std::string::npos) *why = "You cannot travel to your friend when enemies are nearby.";
        return false;
    }
    return true;
}

// El tiempo pasa de golpe: reloj, misiones, y cada cual en su sitio
void GameWorld::passTime(double hours, bool sleeping) {
    if (hours <= 0) return;
    sleeping_ = sleeping;
    x_.sleepHours = sleeping ? hours : 0;
    // Por horas, para que los guiones de misión vean pasar el reloj
    for (double left = hours; left > 0; left -= 1) {
        advanceHours(std::min(1.0, left));
        rt_.tick(QuestRuntime::kDefaultDelay);
        if (menu_.kind != MessageBox::kNotification && !menu_.buttons.empty()) break;  // un guion interrumpe
    }
    hooks_.actors->timePassed(hours, sleeping);
    // El menú de dormir también es MenuMode: ahí miran los guiones IsPCSleeping (Deep Sleep). Al despertar, para que lo que
    // den no se gaste durmiendo
    if (sleeping) {
        rt_.runMenuMode();
        // Y el de la cama, solo el de esa: las del jugador (PlayerBedSCRIPT) dan así el Well Rested
        if (const RefState* b = bed_ ? ref(bed_) : nullptr) rt_.runObjectScript(bed_, b->script, 1 /* MenuMode */);
        bed_ = 0;
    }
    sleeping_ = false;
    if (!inCharGen_) {
        const std::vector<uint32_t> list = actors_;
        for (uint32_t id : list) {
            RefState* a = ref(id);
            if (!a || !here(*a) || !settle(id)) continue;
            a = ref(id);
            if (here(*a)) view_.moveRef(id, a->pos, a->rot);
            else hideAway(id);
        }
        const uint32_t space = player().world ? player().world : player().cell;
        settleArrivals(space);
        std::vector<uint32_t> came;
        if (auto it = actorsOf_.find(space); it != actorsOf_.end())
            for (uint32_t id : it->second)
                if (RefState* a = ref(id);
                    a && here(*a) && std::find(hereRefs_.begin(), hereRefs_.end(), id) == hereRefs_.end())
                    came.push_back(id);
        for (uint32_t id : came) addHere(id);
        syncView(came);
    }
    updateKeepers(false);
    log("  pasan " + std::to_string(int(hours + 0.5)) + " horas: son las " + std::to_string(int(hour())));
}

bool GameWorld::fastTravel(uint32_t marker) {
    if (!canFastTravel()) return false;
    MapMarker m;
    readMarker(marker, m);
    RefState* s = ref(marker);
    if (!s || m.state != 2) return false;
    // El jugador aparece en el punto enlazado al marcador, si lo tiene
    const RefState* to = s->linkedRef ? ref(s->linkedRef) : s;
    if (!to) to = s;
    float from[3], at[3];
    std::memcpy(from, player().pos, sizeof from), std::memcpy(at, to->pos, sizeof at);
    onMap(player().world, from), onMap(to->world, at);
    const double hours = flat(at, from) / 170.0 * 30.0 / 3600.0;  // a paso ligero, con el reloj del juego
    log("  viaje rápido a " + m.name + " (" + std::to_string(int(hours * 60)) + " min)");
    advanceHours(hours);
    const float none[3] = {0, 0, 0};
    moveTo(QuestRuntime::kPlayerRef, to->ref, none);
    if (saveOnTravel) autosavePending_ = true;
    return true;
}

// ------------------------------------------------------------------ objetos que se rompen

const Destruction& GameWorld::destruction(uint32_t base) {
    auto [it, fresh] = destructions_.try_emplace(base);
    if (fresh) readDestruction(esm_, base, it->second);
    return it->second;
}

void GameWorld::damageObject(uint32_t id, float damage, uint32_t by) {
    const RefState* s = ref(id);
    if (!s || s->actor || damage <= 0) return;
    const Destruction& d = destruction(s->base);
    auto it = x_.objectHealth.find(id);
    if (it == x_.objectHealth.end() && x_.destroyed.count(id)) return;  // lo dio por roto un guion
    if (d.health <= 0) {  // sin datos de rotura: un golpe de guion basta
        x_.destroyed.insert(id);
        return;
    }
    if (it == x_.objectHealth.end()) it = x_.objectHealth.emplace(id, d.health).first;
    if (it->second <= 0) return;
    const int was = d.stageAt(it->second);
    float left = std::max(0.0f, it->second - damage);
    int now = d.stageAt(left);
    for (int i = was + 1; i <= now; ++i)
        if (d.stages[size_t(i)].flags & DestroyStage::kCap) {  // el golpe se queda en esta
            left = std::max(left, d.health * float(d.stages[size_t(i)].percent) / 100);
            now = d.stageAt(left);
            break;
        }
    it->second = left;
    if (left <= 0) x_.destroyed.insert(id);
    if (trade && !visiting_ && now != was) trade->refBroken(id, left);
    uint32_t& last = burning_[id];
    if (by) last = by;
    by = last;
    const uint32_t script = s->script;
    const float pos[3] = {s->pos[0], s->pos[1], s->pos[2]};
    for (int i = was + 1; i <= now; ++i) {  // d no se mueve de sitio (std::map); s sí puede, con lo que haga el guion
        const DestroyStage& g = d.stages[size_t(i)];
        if (g.flags & DestroyStage::kDestroy) x_.destroyed.insert(id);
        log("  se rompe " + name(id) + ": etapa " + std::to_string(g.number) + " (" + std::to_string(g.percent) + " %)");
        const RefState* o = ref(id);
        const bool seen = o && here(*o);
        if (seen) hooks_.combat->objectStage(id, pos, g.number, g.explosion, by);
        if (seen && g.look) view_.setLook(id, g.look, 0);
        if (g.flags & DestroyStage::kDisable) setEnabled(id, false);
        if (script) rt_.runObjectScript(id, script, 35, 0, uint32_t(g.number));
    }
}

int GameWorld::destructionStage(uint32_t id) {
    const RefState* s = ref(id);
    if (!s) return 0;
    const Destruction& d = destruction(s->base);
    auto it = x_.objectHealth.find(id);
    if (it == x_.objectHealth.end() || d.health <= 0) return x_.destroyed.count(id) ? 1 : 0;
    const int at = d.stageAt(it->second);
    return at < 0 ? 0 : d.stages[size_t(at)].number;
}

int GameWorld::objectLook(uint32_t id) {
    auto it = x_.objectHealth.find(id);
    const RefState* s = it == x_.objectHealth.end() ? nullptr : ref(id);
    return s ? destruction(s->base).lookAt(it->second) : 0;
}

void GameWorld::repairObject(uint32_t id) {
    x_.destroyed.erase(id);
    burning_.erase(id);
    if (!x_.objectHealth.erase(id)) return;
    const RefState* s = ref(id);
    if (!s || !here(*s)) return;
    hooks_.combat->objectStage(id, s->pos, -1, 0, 0);
    view_.setLook(id, 0, 0);
}

void GameWorld::burnObjects(float dt) {
    constexpr float kEvery = 0.25f;
    if ((burnTimer_ += dt) < kEvery) return;
    const float step = burnTimer_;
    burnTimer_ = 0;
    std::vector<std::pair<uint32_t, float>> hurt;
    for (auto it = burning_.begin(); it != burning_.end();) {
        const RefState* s = ref(it->first);
        auto h = x_.objectHealth.find(it->first);
        if (!s || !s->enabled || !here(*s) || h == x_.objectHealth.end() || h->second <= 0) { it = burning_.erase(it); continue; }
        const Destruction& d = destruction(s->base);
        const int at = d.stageAt(h->second);
        if (at >= 0 && d.stages[size_t(at)].burn > 0) hurt.push_back({it->first, d.stages[size_t(at)].burn * step});
        ++it;
    }
    for (const auto& [id, damage] : hurt) damageObject(id, damage);
}

void GameWorld::objectBlast(uint32_t id, uint32_t base, uint32_t owner, float damage) {
    if (destruction(base).health > 0) damageObject(id, damage, owner);
}

// La caja del modelo (OBND) para lo que la lleva dentro: en el original es un volumen sin cuerpo del propio NIF
void GameWorld::fillModelBox(RefState& s) {
    s.modelBox = false;
    const Record* r = s.baseType == fourcc("ACTI") ? esm_.byFormId(s.base) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || !esm_.subRecords(*r, subs, scratch)) return;
    bool model = false;
    const uint8_t* box = nullptr;
    for (const SubRecord& sr : subs) {
        if (sr.type == fourcc("OBND") && sr.size >= 12) box = sr.data;
        else if (sr.type == fourcc("MODL")) model = true;
    }
    if (!model || !box) return;
    for (int i = 0; i < 3; ++i) {
        const float lo = float(int16_t(box[i * 2] | (box[i * 2 + 1] << 8))), hi = float(int16_t(box[i * 2 + 6] | (box[i * 2 + 7] << 8)));
        s.box[i] = (hi - lo) / 2;
        s.boxMid[i] = (hi + lo) / 2;
    }
    s.modelBox = s.box[0] > 0 && s.box[1] > 0 && s.box[2] > 0;
}

void GameWorld::shotThrough(const float from[3], const float to[3], uint32_t attacker, uint32_t weapon) {
    if (!weapon) return;
    std::vector<uint32_t> hit;
    for (uint32_t id : scripted_) {
        const RefState* s = ref(id);
        if (!s || !s->modelBox || !s->enabled || !here(*s) || !rt_.scriptHasBlock(s->script, 9 /* OnHitWith */)) continue;
        // El tramo contra la caja, en sus ejes
        const float c = std::cos(s->rot[2]), sn = std::sin(s->rot[2]);
        float a[3], d[3];
        for (int k = 0; k < 2; ++k) {
            const float* p = k ? to : from;
            const float x = p[0] - s->pos[0], y = p[1] - s->pos[1];
            const float l[3] = {c * x - sn * y - s->boxMid[0], sn * x + c * y - s->boxMid[1], p[2] - s->pos[2] - s->boxMid[2]};
            for (int i = 0; i < 3; ++i) (k ? d : a)[i] = k ? l[i] - a[i] : l[i];
        }
        float t0 = 0, t1 = 1;
        for (int i = 0; i < 3 && t0 <= t1; ++i) {
            if (std::fabs(d[i]) < 1e-4f) {
                if (std::fabs(a[i]) > s->box[i]) t1 = -1;
                continue;
            }
            float u = (-s->box[i] - a[i]) / d[i], v = (s->box[i] - a[i]) / d[i];
            if (u > v) std::swap(u, v);
            t0 = std::max(t0, u), t1 = std::min(t1, v);
        }
        if (t0 <= t1) hit.push_back(id);
    }
    for (uint32_t id : hit) actorHit(id, attacker, weapon);
}

// Un disparo mandado (UseWeapon, o un paquete de usar un arma). Contra un objeto da siempre en el blanco; si el
// blanco es una marca, en lo que haya allí que se pueda romper (los helicópteros de la misión final).
void GameWorld::useWeaponAt(uint32_t actor, uint32_t weapon, uint32_t target, int shots) {
    hooks_.combat->fireWeapon(actor, weapon, target);
    const RefState* t = ref(target);
    if (!t || t->actor) return;
    uint32_t hit = target;
    if (t->baseType == fourcc("STAT") || t->trigger) {
        hit = 0;
        float best = 700;
        const float at[3] = {t->pos[0], t->pos[1], t->pos[2]};
        for (uint32_t id : scripted_) {
            const RefState* o = ref(id);
            if (!o || !o->enabled || o->actor || o->trigger || x_.destroyed.count(id) || !rt_.scriptHasBlock(o->script, 35)) continue;
            const float dx = o->pos[0] - at[0], dy = o->pos[1] - at[1], d = std::sqrt(dx * dx + dy * dy);
            if (d < best) best = d, hit = id;
        }
    }
    for (int i = 0; hit && i < std::max(1, shots); ++i) objectHit(hit, actor, weapon);
}

void GameWorld::objectHit(uint32_t id, uint32_t attacker, uint32_t weapon) {
    float damage = 10;
    const Record* r = esm_.byFormId(weapon);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && r->type == fourcc("WEAP") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& sr : subs)  // valor, salud, peso, daño
            if (sr.type == fourcc("DATA") && sr.size >= 14) damage = float(int16_t(sr.data[12] | (sr.data[13] << 8)));
    if (RefState* s = ref(id); s && !s->actor && destruction(s->base).health > 0) damageObject(id, damage, attacker);
    actorHit(id, attacker, weapon);
}

}  // namespace f3
