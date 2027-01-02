// Sentarse y levantarse: lo mismo para todos los personajes (paquetes, pasear, cargar partida) y para el jugador.
//
// Un mueble tiene uno o varios sitios. Se va a la marca de uno libre, se encara, se sienta con su animación, se queda, y
// para irse se levanta y no anda hasta que acaba. Estados: 0 nada, 2 sentándose, 3 sentado, 4 levantándose (lo que
// devuelve GetSitting). Las animaciones son las del árbol IDLE del ESM, con sus condiciones.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/esm.h"
#include "world/game_world.h"

namespace f3 {

namespace {
constexpr float kSitTurn = 6;       // rad/s al encararse
constexpr float kSameSeat = 20;     // dos entradas que acaban a menos de esto son el mismo asiento (silla por los dos lados)
constexpr double kNoWay = 120;      // a un mueble sin camino no se vuelve a intentar ir en este tiempo (s)
constexpr double kGestureIn = 0.25; // lo que tarda un gesto en entrar (el fundido de IdlePlayer)
constexpr float kOffMesh = 60;      // una marca más lejos de la malla que esto no se alcanza
}  // namespace

// ---------------------------------------------------------------- sitios

const std::vector<SeatSpot>& GameWorld::spotsOf(uint32_t base) {
    auto it = spots_.find(base);
    if (it != spots_.end()) return it->second;
    std::vector<FurnitureMarker> marks;
    view_.furnitureMarks(base, marks);
    return spots_.emplace(base, seatSpots(esm_, base, marks)).first->second;
}

bool GameWorld::seatSpot(uint32_t furniture, int place, SeatSpot& out) {
    const RefState* f = ref(furniture);
    if (!f || f->baseType != fourcc("FURN")) return false;
    const std::vector<SeatSpot>& all = spotsOf(f->base);
    if (place < 0 || size_t(place) >= all.size()) return false;
    out = placeSeat(all[size_t(place)], f->pos, f->rot[2]);
    return true;
}

// El primer sitio que nadie ocupa ni tiene pedido, como el original. near: para el jugador, el de la marca más cercana.
// Al jugador no le cuentan los pedidos: si está vacío es suyo, aunque alguien vaya de camino.
int GameWorld::freePlace(uint32_t furniture, uint32_t who, const float* near) {
    const RefState* f = ref(furniture);
    if (!f || !f->enabled || f->baseType != fourcc("FURN")) return -1;
    const std::vector<SeatSpot>& all = spotsOf(f->base);
    std::vector<int> taken;
    auto note = [&](uint32_t id) {
        const RefState* o = id == who ? nullptr : ref(id);
        if (!o || !o->enabled) return;
        if (o->sittingOn == furniture) taken.push_back(o->sitPlace);
        if (o->furnitureGoal == furniture && who != QuestRuntime::kPlayerRef) taken.push_back(o->goalPlace);
    };
    for (uint32_t id : actors_) note(id);
    note(QuestRuntime::kPlayerRef);
    int pick = -1;
    float best = 1e18f;
    for (size_t i = 0; i < all.size(); ++i) {
        const bool busy = std::any_of(taken.begin(), taken.end(), [&](int t) {
            if (t < 0 || size_t(t) >= all.size()) return false;
            const SeatSpot& o = all[size_t(t)];
            return size_t(t) == i || std::hypot(o.pos[0] - all[i].pos[0], o.pos[1] - all[i].pos[1]) < kSameSeat;
        });
        if (busy) continue;
        if (!near) return int(i);
        const SeatSpot s = placeSeat(all[i], f->pos, f->rot[2]);
        const float d = std::hypot(s.mark[0] - near[0], s.mark[1] - near[1]);
        if (d < best) best = d, pick = int(i);
    }
    return pick;
}

bool GameWorld::reachable(const RefState& a, uint32_t furniture, const SeatSpot& s) {
    if (const auto no = noWay_.find({a.ref, furniture}); no != noWay_.end() && time_ < no->second) return false;
    const std::vector<uint32_t> cells = navCells(a.world, a.cell, s.mark);
    if (NavWorld::Spot n = nav().locate(cells, s.mark, 250)) return std::hypot(n.p[0] - s.mark[0], n.p[1] - s.mark[1]) < kOffMesh;
    return !nav().locate(cells, a.pos, 500);  // sin malla no se sabe: se intenta
}

// ---------------------------------------------------------------- animaciones (árbol IDLE)

void GameWorld::loadSeatIdles() {
    if (!seatIdles_.empty()) return;
    seatIdles_.emplace_back();
    struct Raw { SeatIdle node; uint32_t parent = 0, prev = 0; std::string folder; };
    std::map<uint32_t, Raw> all;
    std::map<uint32_t, std::vector<uint32_t>> kids;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm_.records()) {
        if (r.type != fourcc("IDLE") || !esm_.subRecords(r, subs, scratch)) continue;
        Raw n;
        n.node.id = r.formId;
        std::vector<Condition> group;
        for (const SubRecord& s : subs) {
            Condition c;
            if (s.type == fourcc("MODL")) {
                n.node.kf.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
                n.folder = n.node.kf;
                if (n.node.kf.size() < 4 || n.node.kf[n.node.kf.size() - 3] != '.') n.node.kf.clear();  // solo la carpeta
            } else if (s.type == fourcc("ANAM") && s.size >= 8) {
                std::memcpy(&n.parent, s.data, 4);
                std::memcpy(&n.prev, s.data + 4, 4);
            } else if (s.type == fourcc("DATA") && s.size >= 3) {
                n.node.endless = s.data[2] == 255;  // veces que se repite, como mucho
                n.node.stops = (s.data[0] & 0x80) != 0;
                n.node.loose = (s.data[0] & 0x40) != 0;
                int16_t rest = 0;
                if (s.size >= 6) std::memcpy(&rest, s.data + 4, 2);
                n.node.rest = std::max<float>(rest, 0);
            } else if (s.type == fourcc("CTDA") && readCondition(s, c)) {
                n.node.off |= c.function == 242;
                n.node.hit |= c.function == 391;
                group.push_back(c);
                if (!(c.flags & 1)) n.node.groups.push_back(std::move(group)), group.clear();
            }
        }
        if (!group.empty()) n.node.groups.push_back(std::move(group));
        // Primero lo que descarta ramas enteras: qué está haciendo y en qué marca
        std::stable_partition(n.node.groups.begin(), n.node.groups.end(), [](const std::vector<Condition>& g) {
            return g[0].function == 159 || g[0].function == 160 || g[0].function == 49;
        });
        all[r.formId] = std::move(n);
    }
    // Los sueltos no cuelgan de nadie. Las ramas de arriba, por la carpeta del esqueleto al que le sirven
    std::map<std::string, std::vector<uint32_t>> tops;
    for (const auto& [id, n] : all) {
        if (n.node.loose) continue;
        if (n.parent) { kids[n.parent].push_back(id); continue; }
        std::string f = n.folder;
        for (char& c : f) c = char(std::tolower(uint8_t(c)));
        if (const size_t at = f.find("\\idleanims"); at != std::string::npos) tops[f.substr(0, at)].push_back(id);
    }
    std::function<size_t(uint32_t)> add;
    // En el orden en el que las mira el original: cada una dice cuál va antes
    const auto inOrder = [&](std::vector<uint32_t> rest, const std::function<void(uint32_t)>& each) {
        for (uint32_t prev = 0; !rest.empty();) {
            auto it = std::find_if(rest.begin(), rest.end(), [&](uint32_t k) { return all[k].prev == prev; });
            if (it == rest.end()) it = rest.begin();
            prev = *it;
            rest.erase(it);
            each(prev);
        }
    };
    add = [&](uint32_t id) {
        const size_t at = seatIdles_.size();
        seatIdles_.push_back(all[id].node);
        inOrder(kids[id], [&](uint32_t k) {
            const size_t child = add(k);
            seatIdles_[at].kids.push_back(child);
        });
        return at;
    };
    const Record* sit = esm_.byEditorId("FurnitureIdles");
    for (const char* top : {"FurnitureIdles", "DialogueIdles", "EatIdles"})
        if (const Record* r = esm_.byEditorId(top); r && all.count(r->formId)) all[r->formId].node.basic = true;
    for (const auto& [folder, ids] : tops)
        inOrder(ids, [&, &roots = idleRoots_[folder]](uint32_t k) {
            roots.push_back(add(k));
            if (sit && sit->formId == k) seatIdles_[0].kids.push_back(roots.back());  // también la de sentarse y levantarse
        });
}

// La animación que le toca (state: 1 la postura, 2 sentarse, 4 levantarse). Si le atacan, el árbol da la salida rápida.
const GameWorld::SeatIdle* GameWorld::seatIdle(uint32_t who, uint32_t furnitureBase, int type, int state) {
    loadSeatIdles();
    seatAsk_ = {who, furnitureBase, type, state};
    std::function<const SeatIdle*(size_t)> look = [&](size_t i) -> const SeatIdle* {
        for (size_t k : seatIdles_[i].kids) {
            const SeatIdle& n = seatIdles_[k];
            bool ok = true;
            for (size_t g = 0; ok && g < n.groups.size(); ++g) ok = evalConditions(n.groups[g], who, 0, rt_);
            if (!ok) continue;
            if (!n.kf.empty()) return &n;
            if (const SeatIdle* in = look(k)) return in;
        }
        return nullptr;
    };
    const SeatIdle* out = look(0);
    seatAsk_ = SeatAsk();
    return out;
}

SeatClips GameWorld::seatClips(uint32_t who, uint32_t furnitureBase, int type) {
    SeatClips c;
    if (const SeatIdle* n = seatIdle(who, furnitureBase, type, 1)) c.pose = n->kf;
    if (const SeatIdle* n = seatIdle(who, furnitureBase, type, 2)) c.enter = n->kf;
    if (const SeatIdle* n = seatIdle(who, furnitureBase, type, 4)) c.exit = n->kf;
    return c;
}

// GetSitting / GetSleeping: 0 no, 2 sentándose, 3 sentado, 4 levantándose. Haciendo algo de pie (un conducto por el que
// se mete, una pizarra), 2 mientras dura el primer gesto: siempre, si es de los que no se acaban. Lo miran los guiones
// de Zeta, Anchorage y Point Lookout para saber cuándo ha entrado.
int GameWorld::sitState(uint32_t id, bool bed) {
    if (seatAsk_.who == id && id) return (seatAsk_.type < 10) == bed ? seatAsk_.state : 0;
    const RefState* s = ref(id);
    if (!s || !s->sittingOn) return 0;
    SeatSpot spot;
    if (!seatSpot(s->sittingOn, s->sitPlace, spot)) return bed ? 0 : s->sitStep;
    if (spot.type <= 20) return (bed ? spot.bed() : spot.seat()) ? s->sitStep : 0;
    if (bed) return 0;
    const auto until = enterUntil_.find(id);
    return s->sitStep == kSeated && (until == enterUntil_.end() || time_ < until->second) ? int(kSitting) : s->sitStep;
}

int GameWorld::furnitureMarker(uint32_t id) {
    if (seatAsk_.who == id && id) return seatAsk_.type;
    const RefState* s = ref(id);
    SeatSpot spot;
    return s && s->sittingOn && seatSpot(s->sittingOn, s->sitPlace, spot) ? spot.type : 0;
}

// Un gesto (de paquete, frase o guion). Sentándose o levantándose no se corta esa animación: keep lo deja para después.
float GameWorld::gesture(uint32_t id, const std::string& idle, bool keep) {
    if (!idle.empty()) lastIdle_[id] = idle;
    const RefState* s = ref(id);
    if (!s || id == QuestRuntime::kPlayerRef || !seatBusy(*s)) {
        if (s && s->sittingOn && !idle.empty()) gestureAt_[id] = time_;
        const float d = view_.playAnim(id, idle);
        gestureUntil_[id] = idle.empty() ? 0 : d <= 0 ? time_ + 1 : endlessIdle(idle) ? 1e18 : time_ + d + 0.1;
        if (id == QuestRuntime::kPlayerRef) {
            playerAnim_ = {};
            if (!idle.empty() && d > 0) playerAnim_.idle = idle, playerAnim_.length = d;
        }
        return d;
    }
    if (idle.empty()) lateIdle_.erase(id);
    else if (keep) lateIdle_[id] = idle;
    return -1;
}

// ---------------------------------------------------------------- sentarse

// Ya en la marca (now: aparece sentado, sin animación)
bool GameWorld::beginSit(RefState& a, uint32_t furniture, int place, bool now) {
    SeatSpot s;
    if (!seatSpot(furniture, place, s)) return false;
    a.sittingOn = furniture;
    a.sitPlace = place;
    a.sitLeave = false;
    a.furnitureGoal = 0;
    std::memcpy(a.pos, s.pos, sizeof(a.pos));
    a.rot[0] = a.rot[1] = 0;
    a.rot[2] = s.yaw;
    stopWalking(a.ref);
    a.sitStep = kSeated;
    a.sitLeft = 0;
    enterUntil_.erase(a.ref);
    gestureUntil_.erase(a.ref);
    log("  " + name(a.ref) + (now ? " aparece en " : " usa ") + name(furniture) + " (sitio " + std::to_string(place) + ", tipo " +
        std::to_string(s.type) + ")");
    if (!here(a)) return true;
    float d = 0;
    if (s.bed() || s.seat()) d = view_.sit(a.ref, now ? SitPhase::kSeated : SitPhase::kEnter, seatClips(a.ref, baseOf(furniture), s.type));
    view_.moveRef(a.ref, a.pos, a.rot);
    if (!now && d > 0) a.sitStep = kSitting, a.sitLeft = d;
    return true;
}

// Se tiene que ir: se levanta con su animación (si aún se está sentando, al acabar; si acaba de empezar un gesto, como
// el original, cuando termine de entrar en él)
void GameWorld::requestStand(RefState& a) {
    a.furnitureGoal = 0;
    if (!a.sittingOn || a.sitStep == kStanding) return;
    const auto g = gestureAt_.find(a.ref);
    if (a.sitStep == kSitting || (g != gestureAt_.end() && time_ - g->second < kGestureIn)) {
        a.sitLeave = true;
        return;
    }
    SeatSpot s;
    float d = 0;
    if (here(a) && seatSpot(a.sittingOn, a.sitPlace, s) && (s.bed() || s.seat())) d = view_.sit(a.ref, SitPhase::kExit, seatClips(a.ref, baseOf(a.sittingOn), s.type));
    log("  " + name(a.ref) + " se levanta de " + name(a.sittingOn));
    a.sitStep = kStanding;
    a.sitLeave = false;
    a.sitLeft = d;
    if (d <= 0) finishStand(a);
}

// De pie en la marca, de espaldas al asiento
void GameWorld::finishStand(RefState& a) {
    SeatSpot s;
    if (seatSpot(a.sittingOn, a.sitPlace, s) && (s.bed() || s.seat())) {
        std::memcpy(a.pos, s.mark, sizeof(a.pos));
        a.rot[2] = std::remainder(s.markYaw + 3.14159265f, 6.2831853f);
    }
    releaseSeat(a);
    if (here(a)) view_.moveRef(a.ref, a.pos, a.rot);
}

// Deja el mueble sin más: muere, un guion lo mueve, cambia de celda, lo desactivan. No cambia dónde está.
void GameWorld::releaseSeat(RefState& a) {
    const bool was = a.sittingOn != 0;
    // Lo que hacía de pie allí (fregar en la barra) se acaba con el sitio, como en el original: se iba andando fregando
    SeatSpot s;
    if (was && a.ref != QuestRuntime::kPlayerRef && seatSpot(a.sittingOn, a.sitPlace, s) && s.type > 20) {
        view_.playAnim(a.ref, "");
        enterUntil_.erase(a.ref);
    }
    a.sittingOn = a.furnitureGoal = 0;
    a.sitPlace = a.goalPlace = 0;
    a.sitStep = 0;
    a.sitLeft = 0;
    a.sitLeave = false;
    if (was) view_.sit(a.ref, SitPhase::kNone, {});
}

// Va a un mueble y se sienta. Se llama en cada paso hasta kDone (sentado) o kNoSeat (ocupado o no se llega).
// anyOther: le vale otro mueble, así que si no hay camino a este se deja; si no, walkStep acaba poniéndolo en su sitio.
GameWorld::SitGo GameWorld::goSit(RefState& a, uint32_t furniture, float speed, float dt, bool anyOther) {
    const uint32_t id = a.ref;
    if (a.sittingOn) {
        if (a.sittingOn != furniture) {
            requestStand(a);
            return SitGo::kGoing;
        }
        return a.sitStep == kSeated ? SitGo::kDone : SitGo::kGoing;
    }
    // Su sitio: pedido desde que echa a andar, para que nadie más vaya a él
    if (a.furnitureGoal != furniture || a.goalPlace < 0) {
        a.furnitureGoal = 0;
        a.goalPlace = freePlace(furniture, id);
        if (a.goalPlace >= 0) a.furnitureGoal = furniture;
    }
    SeatSpot s;
    if (!a.furnitureGoal || !seatSpot(furniture, a.goalPlace, s)) return SitGo::kNoSeat;
    // Acaba de montarse la celda: quien ya estaba con ese paquete aparece en su asiento, no yendo a él
    if (const auto was = settled_.find(id); was != settled_.end() && time_ - was->second < 0.5) {
        settled_.erase(was);
        beginSit(a, furniture, a.goalPlace, true);
        return SitGo::kDone;
    }
    float d = std::hypot(s.mark[0] - a.pos[0], s.mark[1] - a.pos[1]);
    if (d > 3 || std::fabs(s.mark[2] - a.pos[2]) > 110) {
        const float left = walkStep(a, s.mark, 1, speed, dt);
        if (anyOther && left > 1 && walkers_[id].waited > 3) {
            noWay_[{id, furniture}] = time_ + kNoWay;
            a.furnitureGoal = 0;
            stopWalking(id);
            return SitGo::kNoSeat;
        }
        if (left > 1) return SitGo::kGoing;
        // La malla acaba un poco antes de la marca (los muebles la recortan): los últimos pasos, derecho
        d = std::hypot(s.mark[0] - a.pos[0], s.mark[1] - a.pos[1]);
        if (d > kOffMesh * 2) {
            a.furnitureGoal = 0;
            stopWalking(id);
            return SitGo::kNoSeat;
        }
        if (d > 3) {
            const float k = std::min(1.0f, speed * dt / d);
            const float turn = std::remainder(std::atan2(s.mark[0] - a.pos[0], s.mark[1] - a.pos[1]) - a.rot[2], 6.2831853f);
            for (int i = 0; i < 3; ++i) a.pos[i] += (s.mark[i] - a.pos[i]) * k;
            a.rot[2] += std::clamp(turn, -kSitTurn * dt, kSitTurn * dt);
            hooks_.combat->walking(id, speed);
            view_.moveRef(id, a.pos, a.rot);
            return SitGo::kGoing;
        }
    }
    stopWalking(id);
    hooks_.combat->walking(id, 0);
    const float turn = std::remainder(s.markYaw - a.rot[2], 6.2831853f);
    if (std::fabs(turn) > 0.05f) {
        a.rot[2] += std::clamp(turn, -kSitTurn * dt, kSitTurn * dt);
        view_.moveRef(id, a.pos, a.rot);
        return SitGo::kGoing;
    }
    if (!beginSit(a, furniture, a.goalPlace, false)) return SitGo::kNoSeat;
    return a.sitStep == kSeated ? SitGo::kDone : SitGo::kGoing;
}

// Al camarero que estaba con un gesto de la barra se le habla y contesta apoyado en ella, si tiene al jugador delante
// (IDLE BartenderDialogue, con sus condiciones); al acabar, sigue con lo suyo
void GameWorld::barTalk() {
    if (barTalk_ && barTalk_ != conversation_) {
        const uint32_t id = barTalk_;
        barTalk_ = 0;
        const RefState* was = ref(id);
        if (was && lastIdle_[id] == "BartenderDialogue") gesture(id, "");
        if (RefState* a = ref(id); a && a->sittingOn && a->sitStep == kSeated) a->sitLeft = 0;
        if (const auto r = roam_.find(id); r != roam_.end()) r->second.idle = 0;
    }
    if (!conversation_ || conversation_ == askedBar_) {
        if (!conversation_) askedBar_ = 0;
        return;
    }
    const uint32_t id = askedBar_ = conversation_;
    const Record* r = esm_.byEditorId("BartenderDialogue");
    const RefState* a = ref(id);
    if (!r || !a || seatBusy(*a)) return;
    idleAllowed(r->formId, id);
    for (const std::vector<Condition>& g : idleNodes_[r->formId].groups)  // las de sus padres dicen que está en un diálogo, y lo está
        if (!evalConditions(g, id, 0, rt_)) return;
    if (gesture(id, name(r->formId)) > 0) barTalk_ = id;
}

// Los que se están sentando o levantando
void GameWorld::runSeats(float dt) {
    barTalk();
    const std::vector<uint32_t> list = actors_;
    for (uint32_t id : list) {
        RefState* a = ref(id);
        if (!a || !a->sittingOn || id == QuestRuntime::kPlayerRef || x_.noAi.count(id)) continue;
        const RefState* f = ref(a->sittingOn);
        if (!f || !f->enabled || !sameSpace(*f, *a)) {  // se han llevado el mueble: se queda de pie al lado, no donde estaba
            if (f && sameSpace(*f, *a)) finishStand(*a);
            else releaseSeat(*a);
            continue;
        }
        if (a->sitStep == kSeated && (a->sitLeave || hooks_.combat->isInCombat(id))) {
            requestStand(*a);
            continue;
        }
        if (a->sitStep == kSeated) {
            // De pie en un fogón, una pizarra, la barra: un gesto detrás de otro mientras siga ahí
            SeatSpot s;
            if (barTalk_ != id && (a->sitLeft -= dt) <= 0 && seatSpot(a->sittingOn, a->sitPlace, s) && s.type > 20) {
                const SeatIdle* n = inScene(id) ? nullptr : seatIdle(id, f->base, s.type, 2);
                // Cada gesto empieza en la marca, como en el original: si algo lo ha movido o girado, vuelve a ella
                if (n && (std::hypot(a->pos[0] - s.pos[0], a->pos[1] - s.pos[1]) > 1 || std::fabs(std::remainder(a->rot[2] - s.yaw, 6.2831853f)) > 0.02f)) {
                    std::memcpy(a->pos, s.pos, sizeof(a->pos));
                    a->rot[2] = s.yaw;
                    view_.moveRef(id, a->pos, a->rot);
                }
                const float d = n ? gesture(id, name(n->id)) : 0;
                a->sitLeft = d > 0 ? d + 0.1f : 5;  // que el mismo otra vez no lo encuentre aún sin acabar
                if (!inScene(id)) enterUntil_.try_emplace(id, d <= 0 ? time_ : n->endless ? 1e18 : time_ + d);
            }
            continue;
        }
        if ((a->sitLeft -= dt) > 0) continue;
        a->sitLeft = 0;
        if (a->sitStep == kStanding) {
            finishStand(*a);
        } else {
            a->sitStep = kSeated;
            if (a->sitLeave) {
                a->sitLeave = false;
                requestStand(*a);
            }
        }
        if (auto late = lateIdle_.find(id); late != lateIdle_.end() && !seatBusy(*a)) {
            const std::string idle = late->second;
            lateIdle_.erase(late);
            gesture(id, idle);
        }
    }
}

// Partida cargada o celda recién montada: el sitio sale otra vez del mueble, no de lo guardado
void GameWorld::showSeated(RefState& s) {
    SeatSpot spot;
    if (!seatSpot(s.sittingOn, s.sitPlace, spot)) return;
    std::memcpy(s.pos, spot.pos, sizeof(s.pos));
    s.rot[2] = spot.yaw;
}

// ---------------------------------------------------------------- el jugador

int GameWorld::playerPlace(uint32_t furniture) {
    const int place = freePlace(furniture, QuestRuntime::kPlayerRef, player().pos);
    SeatSpot s;
    return seatSpot(furniture, place, s) && (s.bed() || s.seat()) ? place : -1;
}

bool GameWorld::sitPlayer(uint32_t furniture) {
    RefState& p = player();
    const int place = playerPlace(furniture);
    SeatSpot s;
    if (!seatSpot(furniture, place, s)) return false;
    // Quien venía a este mueble busca otro sitio, o espera: no se sienta encima
    for (uint32_t id : actors_)
        if (RefState* a = ref(id); a && id != QuestRuntime::kPlayerRef && a->furnitureGoal == furniture) a->furnitureGoal = 0;
    p.sittingOn = furniture;
    p.sitPlace = place;
    p.sitStep = kSeated;
    std::memcpy(p.pos, s.pos, sizeof(p.pos));
    p.rot[2] = s.yaw;
    std::memcpy(playerSeat_, p.pos, sizeof(playerSeat_));
    atSeat_ = false;
    log("  el jugador se sienta en " + name(furniture));
    view_.movePlayer(p.cell, cellName(p.cell), p.pos, p.rot[2]);
    view_.sit(QuestRuntime::kPlayerRef, SitPhase::kSeated, seatClips(QuestRuntime::kPlayerRef, baseOf(furniture), s.type));
    return true;
}

// Dónde queda de pie el jugador: en la marca. Hay muebles pegados a una pared con una marca donde no cabe: de esos, del
// asiento.
bool GameWorld::standSpot(uint32_t furniture, int place, float out[3]) {
    SeatSpot s;
    if (!seatSpot(furniture, place, s)) return false;
    std::memcpy(out, view_.roomToWalk(s.mark) ? s.mark : s.pos, sizeof(s.pos));
    return true;
}

void GameWorld::standUp() {
    RefState& p = player();
    if (!p.sittingOn) return;
    float at[3];
    const bool spot = standSpot(p.sittingOn, p.sitPlace, at);
    releaseSeat(p);
    log("  el jugador se levanta");
    if (!spot) return;
    std::memcpy(p.pos, at, sizeof(p.pos));
    view_.movePlayer(p.cell, cellName(p.cell), p.pos, p.rot[2]);
}

}  // namespace f3
