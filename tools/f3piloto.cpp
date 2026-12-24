// Ver f3piloto.h
#include "f3piloto.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/esm_text.h"

namespace f3 {
namespace {
float flat(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
constexpr uint32_t kPlayer = QuestRuntime::kPlayerRef;

// Lo que hay que saber: cosas que usar, en orden, en una etapa (si al cabo de un rato no avanza)
struct Hint {
    const char* quest;
    int stage;
    std::vector<uint32_t> use;
};
const std::vector<Hint> kHints = {
    // Tranquility Lane: la melodía de la casa abandonada y su terminal
    {"MQ04", 25, {0x2B804, 0x2B800, 0x2B802, 0x2B800, 0x2B7FE, 0x2B802, 0x2B7FC, 0x2B80C}},
    {"MQ04", 35, {0x2B804, 0x2B800, 0x2B802, 0x2B800, 0x2B7FE, 0x2B802, 0x2B7FC, 0x2B80C}},
    // Los supermutantes del Jefferson Memorial
    {"MQ05", 25, {0x9AF53, 0x9AF54, 0x78801, 0x78804, 0x78805, 0x78806, 0x9AF51, 0x9AF52, 0x9AF55, 0x9AF56, 0x9AF57,
                  0x9AF58, 0x9AF59, 0x9AF5A}},
    // La doctora Li ya está dentro, con Lyons
    // Fawkes trae el GECK de la cámara con radiación (si se le sigue); si no, se coge a mano
    {"MQ08", 20, {0x2D9CF, 0x2D9CF, 0x2D9CF, 0x2D9CF, 0x2D9CF, 0x2D9CF, 0x2D9CF, 0x2D9CF, 0x22FC2}},
    {"MQ08", 30, {0x22FC1}},
    // El código de la depuradora (2-1-6)
    {"MQ11", 60, {0xA6B2F, 0xA6B2E, 0xA6ADD, 0xA6ADE, 0xA6B2F, 0xA6B2E, 0xA6ADD, 0xA6ADE}},
    // Alejarse de la puerta de Raven Rock
    {"MQ09", 50, {0x711AC}},
    {"MQ06", 5, {0x19FC5, 0x210E6, 0x19FC5, 0x210E6, 0x19FC5}},
};
}  // namespace

std::string QuestPilot::name(uint32_t id) const {
    std::string n = w_.editorIdOf(id), f = w_.refName(id);
    return f.empty() ? n : n + " (" + f + ")";
}

void QuestPilot::say(const std::string& s) const { std::printf("[%6.2f]   (piloto) %s\n", t_, s.c_str()); }

// Lo siguiente que hay que hacer: el objetivo más nuevo sin cumplir de la primera misión de la lista que tenga
QuestPilot::Goal QuestPilot::pick() {
    Goal best;
    auto look = [&](uint32_t quest) {
        auto qi = db_.quests.find(quest);
        if (qi == db_.quests.end() || w_.questCompleted(quest)) return false;
        bool any = false;
        for (auto k = w_.objectivesShown().rbegin(); k != w_.objectivesShown().rend(); ++k) {
            if (k->first != quest || w_.objectivesDone().count(*k)) continue;
            for (const QuestObjective& o : qi->second.objectives) {
                if (uint32_t(o.index) != k->second) continue;
                any = true;
                Goal g{quest, 0, o.index, o.text};
                // De los destinos, el que menos se ha probado
                int tries = 1 << 30;
                for (uint32_t r : w_.objectiveTargets(quest, o.index)) {
                    int n = uses_[r] * 4 + (w_.isDead(r) && w_.isActor(r) ? 2 : 0);
                    if (n < tries) tries = n, g.ref = r;
                }
                // Un objetivo sin marca a la vista (MQ08: la suya no sale nunca, como en el original): se va igual
                if (!g.ref)
                    for (const QuestTarget& t : o.targets)
                        if (w_.enabled(t.ref) && uses_[t.ref] * 4 < tries) tries = uses_[t.ref] * 4, g.ref = t.ref;
                if (g.ref) {
                    best = g;
                    return true;
                }
                if (best.objective < 0) best = g;
            }
        }
        return any;
    };
    for (uint32_t q : quests)
        if (look(q)) return best;
    if (quests.empty())
        for (const auto& k : w_.objectivesShown())
            if (look(k.first)) return best;
    return best;
}

bool QuestPilot::walk(const float to[3], float stop) {
    float me[3];
    w_.refPos(kPlayer, me);
    const float d = flat(me, to);
    if (d <= stop) {
        // Ya está: a su altura (entre pisos, el piloto no busca escaleras)
        if (std::fabs(me[2] - to[2]) > 20) {
            me[2] = to[2];
            w_.setPlayerPos(me, std::atan2(to[0] - me[0], to[1] - me[1]));
        }
        return true;
    }
    const float speed = d > 3000 ? 2500.0f : 300.0f, s = std::min(d - stop + 1.0f, speed * dt_);
    me[0] += (to[0] - me[0]) / d * s;
    me[1] += (to[1] - me[1]) / d * s;
    me[2] += (to[2] - me[2]) * std::min(1.0f, s / d);
    w_.standUp();
    w_.setPlayerPos(me, std::atan2(to[0] - me[0], to[1] - me[1]));
    return false;
}

// Algo que se pueda usar cerca y que aún no se haya probado: guiones, terminales, gente que quiere hablar
uint32_t QuestPilot::nearThing(const float at[3], float r) {
    for (uint32_t who : w_.wantToTalk())
        if (!used_.count(who) || t_ - used_[who] > 30) return who;
    uint32_t best = 0;
    float bestD = 1e18f;
    auto consider = [&](uint32_t id, float extra) {
        float p[3];
        if (!w_.refPos(id, p)) return;
        const float d = flat(p, at) + std::fabs(p[2] - at[2]) * 2;
        if (d > r || (used_.count(id) && t_ - used_[id] < 90)) return;
        const float cost = d + extra + float(uses_[id]) * 3000;
        if (cost < bestD) bestD = cost, best = id;
    };
    for (uint32_t u : w_.usablesInPlayerCell())
        if (w_.hasActivate(u) || w_.isTerminal(u) || w_.isContainer(u)) consider(u, w_.isContainer(u) ? 600.0f : 0.0f);
    for (uint32_t tr : w_.triggers()) consider(tr, 100);
    for (uint32_t a : w_.actorsHere())
        if (w_.enabled(a) && !w_.isDead(a) && (w_.hostile(a, kPlayer) || !w_.isCreature(a))) consider(a, 300);
    return best;
}

uint32_t QuestPilot::hint() {
    const Quest* end = db_.questByEdid("MQ11");  // la depuradora tiene cuenta atrás: sin esperar
    const bool hurry = end && w_.quests().getStage(end->formId) == 60;
    if (!hurry && t_ - lastProgress_ < stuckAfter * 0.4f) return 0;
    for (const Hint& h : kHints) {
        const Quest* q = db_.questByEdid(h.quest);
        if (!q || !w_.quests().running(q->formId) || w_.quests().getStage(q->formId) != h.stage) continue;
        while (hintAt_ < h.use.size() && (!w_.enabled(h.use[hintAt_]) || w_.isDead(h.use[hintAt_]))) ++hintAt_;
        if (hintAt_ < h.use.size()) return h.use[hintAt_];
    }
    return 0;
}

void QuestPilot::act(const Goal& g) {
    uint32_t ref = g.ref;
    const uint32_t h = hint();
    if (!h && hintAt_ > 0 && t_ - lastProgress_ > stuckAfter * 0.4f && low(g.text).find("activate project") != std::string::npos)
        return;  // ya está puesto el código: que pase lo que tenga que pasar
    if (h) ref = h, used_.erase(h);
    float me[3], to[3];
    w_.refPos(kPlayer, me);
    // "Escucha la holocinta": se ponen las que aún no han sonado
    if (low(g.text).find("listen") != std::string::npos)
        for (uint32_t n : cs_.noteList())
            if (cs_.notePlayable(n) && played_.insert(n).second) {
                say("escucha " + name(n));
                cs_.playNote(n);
                return;
            }
    // "Ponte...": la ropa que lleva encima y que tiene guion
    if (low(g.text).find("put on") != std::string::npos || low(g.text).find("wear") != std::string::npos)
        for (uint32_t it : cs_.itemsOf(kPlayer)) {
            const ItemInfo* in = cs_.items().item(it);
            if (!in || in->kind != ItemKind::Apparel || !in->script || cs_.isEquipped(kPlayer, it)) continue;
            say("se pone " + name(it));
            cs_.equipItem(kPlayer, it, false, false);
            return;
        }
    // "Sigue a...": pegado a él, sin hacer otra cosa
    if (!h && low(g.text).find("follow") != std::string::npos)
        for (uint32_t a : w_.actorsHere())
            if (w_.enabled(a) && !w_.isDead(a) && w_.refName(a).size() > 3 &&
                low(g.text).find(low(w_.refName(a))) != std::string::npos) {
                w_.refPos(a, to);
                if (a != lastRef_) say("sigue a " + name(a)), lastRef_ = a;
                walk(to, 400);
                return;
            }
    // Lo que ya se ha usado varias veces sin que pase nada espera más (hablarle sin parar a alguien lo deja quieto)
    const float wait = uses_[ref] > 3 ? std::min(30.0f * float(uses_[ref] - 2), 240.0f) : 15.0f;
    if (!ref || (used_.count(ref) && t_ - used_[ref] < wait)) {
        // Sin destino (o ya usado sin que pase nada): lo que haya alrededor
        float at[3];
        std::memcpy(at, me, sizeof(at));
        if (ref && w_.sameSpaceAsPlayer(ref)) w_.refPos(ref, at);
        ref = nearThing(at, uses_[ref] > 3 ? 6000.0f : 2500.0f);
        if (!ref) return;
    }
    if (!w_.sameSpaceAsPlayer(ref)) {
        const uint32_t door = w_.doorToward(w_.refCell(ref));
        if (!door) {
            if (t_ - doorTry_ > 20) say("no hay camino hasta " + name(ref) + ", en " + w_.editorIdOf(w_.refCell(ref))), doorTry_ = t_;
            used_[ref] = t_;
            ++uses_[ref];
            return;
        }
        if (door != lastRef_) say("hacia " + name(ref) + " por " + name(door)), lastRef_ = door;
        w_.refPos(door, to);
        if (!walk(to, 60) || t_ - doorTry_ < 3) return;
        doorTry_ = t_;
        const uint32_t cell = w_.playerCellId();
        if (!w_.useTeleportDoor(door) && w_.playerCellId() == cell && !w_.menuOpen()) {
            if (++uses_[door] >= 3) {
                say("TRAMPA: no hay forma de cruzar " + name(door) + (w_.doorLocked(door) ? " (llave)" : ""));
                w_.unlock(door);
                w_.crossDoor(door);
                uses_[door] = 0;
            }
        }
        return;
    }
    w_.refPos(ref, to);
    if (ref != lastRef_) say("va hacia " + name(ref) + (g.text.empty() ? "" : "  [" + g.text + "]")), lastRef_ = ref;
    bool trigger = false;
    for (uint32_t tr : w_.triggers()) trigger = trigger || tr == ref;
    if (!walk(to, trigger ? 4.0f : 60.0f)) return;
    if (ref == h) ++hintAt_;
    used_[ref] = t_;
    const int n = ++uses_[ref];
    if (trigger) return;
    const std::string goal = low(g.text);
    const bool kill = goal.find("without") == std::string::npos && goal.find("kill") != std::string::npos || goal.find("eliminate") != std::string::npos ||
                      goal.find("destroy") != std::string::npos || goal.find("clear ") != std::string::npos ||
                      goal.find("defeat") != std::string::npos;
    if (w_.isActor(ref) && !w_.isDead(ref) && (w_.hostile(ref, kPlayer) || (kill && ref == g.ref))) {
        say("mata a " + name(ref));
        w_.combatHooks().kill(ref, kPlayer);
        return;
    }
    if (w_.isLoadDoor(ref)) {
        say("cruza " + name(ref));
        if (!w_.doorLocked(ref) || uses_[ref] < 2) w_.useTeleportDoor(ref);  // cerrada: ya la abrirá la misión
        return;
    }
    if (w_.isActor(ref) || w_.hasActivate(ref) || w_.isTerminal(ref) || w_.isItem(ref) || w_.isContainer(ref)) {
        say("activa " + name(ref) + (n > 1 ? " (" + std::to_string(n) + ")" : ""));
        if (!w_.activate(ref)) used_[ref] = t_ - 10;
    }
}

void QuestPilot::listActors() {
    float me[3], p[3];
    w_.refPos(kPlayer, me);
    for (uint32_t a : w_.actorsHere()) {
        if (!w_.enabled(a) || !w_.refPos(a, p) || flat(p, me) > 6000) continue;
        std::printf("    %s a %.0f (z %.0f): trato %d, agresión %.0f%s%s, paquete %s\n", name(a).c_str(), flat(p, me), p[2] - me[2],
                    w_.reaction(a, kPlayer), w_.actorValue(a, 0), w_.isDead(a) ? ", muerto" : "",
                    w_.combatHooks().isInCombat(a) ? ", en combate" : "", w_.editorIdOf(w_.currentPackage(a)).c_str());
    }
}

void QuestPilot::watchProgress(const Goal& g) {
    size_t n = w_.objectivesShown().size() + w_.objectivesDone().size();
    for (const auto& [id, q] : db_.quests) {
        if (!w_.quests().running(id) && !stages_.count(id)) continue;
        const int st = w_.quests().getStage(id);
        auto it = stages_.find(id);
        if (it == stages_.end()) {
            stages_[id] = st;
            continue;
        }
        if (it->second != st) {
            it->second = st;
            if (quests.empty() || std::count(quests.begin(), quests.end(), id)) {
                path_.push_back(q.edid + " " + std::to_string(st) + " (" + std::to_string(int(t_)) + " s)");
                ++doneCount_;
                hintAt_ = 0;
                lastProgress_ = t_;
                chosen_.clear();
                used_.clear();
                uses_.clear();
            }
        }
    }
    static size_t last = 0;
    if (n != last) {
        last = n;
        lastProgress_ = t_;
    }
    if (t_ - lastProgress_ < stuckAfter) return;
    lastProgress_ = t_;
    uint32_t q = g.quest;
    if (!q && !quests.empty())
        for (uint32_t c : quests)
            if (w_.quests().running(c) && !w_.quests().completed(c)) { q = c; break; }
    if (!q) return;
    const Quest& quest = db_.quests.at(q);
    const int st = w_.quests().getStage(q);
    std::string s = quest.edid + " etapa " + std::to_string(st) + (g.objective >= 0 ? " objetivo " + std::to_string(g.objective) +
                    " [" + g.text + "] destino " + (g.ref ? name(g.ref) : std::string("ninguno")) : std::string(" sin objetivos"));
    say("ATASCO: " + s);
    if (!stuck_[s]++) listActors();
    if (!push) return;
    for (const QuestStage& x : quest.stages)
        if (int(x.index) > st && !w_.quests().stageDone(q, x.index)) {
            say("TRAMPA: fuerza SetStage " + quest.edid + " " + std::to_string(x.index));
            path_.push_back("(" + quest.edid + " " + std::to_string(x.index) + " forzada)");
            w_.quests().setStage(q, x.index);
            stages_[q] = x.index;
            chosen_.clear();
            used_.clear();
            uses_.clear();
            return;
        }
}

void QuestPilot::tick(float t, float dt) {
    t_ = t;
    dt_ = dt;
    if (!started_) started_ = true, lastProgress_ = t;
    const Goal g = pick();
    watchProgress(g);
    if (w_.menuOpen() || !w_.controlsEnabled() || w_.conversationWith()) return;
    // Con enemigos encima, primero se pelea (el combate por defecto los resuelve solo)
    act(g);
}

int QuestPilot::chooseButton(const MessageBox& m) {
    if (m.buttons.empty()) return 0;
    for (const std::string& p : prefer)
        for (size_t i = 0; i < m.buttons.size(); ++i)
            if (low(m.buttons[i]).find(low(p)) != std::string::npos) return int(i);
    // La opción menos elegida; a igualdad, la primera (la última suele ser despedirse)
    int b = 0, least = 1 << 30;
    for (size_t i = 0; i < m.buttons.size(); ++i) {
        int n = chosen_[m.title + "|" + m.buttons[i]];
        // De un terminal se sale cuando ya se ha probado todo dos veces (unas opciones abren otras)
        if (m.kind == MessageBox::kTerminal && i + 1 == m.buttons.size()) n = std::max(n, 2);
        if (n < least) least = n, b = int(i);
    }
    if (least >= 2) b = int(m.buttons.size()) - 1;
    ++chosen_[m.title + "|" + m.buttons[size_t(b)]];
    return b;
}

void QuestPilot::summary() {
    std::printf("recorrido del piloto:");
    for (const std::string& s : path_) std::printf("\n  %s", s.c_str());
    std::printf("\natascos: %zu", stuck_.size());
    for (const auto& [s, n] : stuck_) std::printf("\n  %s%s", s.c_str(), n > 1 ? (" x" + std::to_string(n)).c_str() : "");
    std::printf("\n");
}

}  // namespace f3
