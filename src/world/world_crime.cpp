// Lo que el mundo da a los delitos del personaje (CrimeWorld, src/world/character_crime.h): de quién es cada cosa y
// cada celda, quién está mirando al jugador, y atacar, matar o pasar el guion de una ventaja.
#include "world/game_world.h"

namespace f3 {
namespace {

uint32_t rd32w(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

}  // namespace

uint32_t GameWorld::refOwner(uint32_t id) {
    if (auto it = x_.owner.find(id); it != x_.owner.end()) return it->second;  // SetOwnership / ClearOwnership
    const RefState* s = ref(id);
    return s ? s->ownerForm : 0;
}

uint32_t GameWorld::cellOwnerData(uint32_t cell) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(cell); r && r->type == fourcc("CELL") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("XOWN") && s.size >= 4) return rd32w(s.data);
    return 0;
}

bool GameWorld::cellPublicData(uint32_t cell) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(cell); r && r->type == fourcc("CELL") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 1) return (s.data[0] & 0x20) != 0;
    return cell == 0;  // el exterior
}

std::vector<uint32_t> GameWorld::onlookers() {
    std::vector<uint32_t> out;
    constexpr uint32_t kPlayer = QuestRuntime::kPlayerRef;
    for (uint32_t id : actors_) {
        const RefState* s = ref(id);
        if (!s || id == kPlayer || !s->enabled || !here(*s) || isDead(id) || x_.unconscious.count(id) ||
            x_.teammates.count(id))
            continue;
        if (hooks_.combat->lineOfSight(id, kPlayer)) out.push_back(id);
    }
    return out;
}

void GameWorld::attackPlayer(uint32_t actor) {
    if (!hooks_.combat->isInCombat(actor)) hooks_.combat->startCombat(actor, QuestRuntime::kPlayerRef);
}

bool GameWorld::fightingPlayer(uint32_t actor) {
    return hooks_.combat->isInCombat(actor) && hooks_.combat->combatTarget(actor) == QuestRuntime::kPlayerRef;
}

void GameWorld::killActor(uint32_t actor, uint32_t killer) {
    if (!isDead(actor)) hooks_.combat->kill(actor, killer);
}

void GameWorld::runPerkScript(const ScriptCode& sc, uint32_t target) { rt_.runResultScript(sc, target, "ventaja"); }

void GameWorld::activateDefault(uint32_t id) {
    plainActivate_ = true;
    activate(id);
    plainActivate_ = false;
}

}  // namespace f3
