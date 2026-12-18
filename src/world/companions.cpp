// Compañeros del jugador: Dogmeat y los que se contratan (Charon, Fawkes, Jericho, Clover, Butch, Cross, RL-3...).
// Todo lo de contratarlos, esperar, las tácticas y despedirlos lo llevan los guiones del juego (misión Followers y
// sus diálogos); aquí está lo que el motor pone de su parte: quién sigue al jugador y cómo.
#include <cmath>
#include <cstring>

#include "world/game_world.h"

namespace f3 {
namespace {
constexpr uint8_t kFollow = 1, kAccompany = 7;
}

bool GameWorld::followsPlayer(uint32_t id) {
    RefState* a = ref(id);
    if (!a || !a->actor) return false;
    const Package* p = package(a->current);
    return p && (p->type == kFollow || p->type == kAccompany) && p->target == QuestRuntime::kPlayerRef;
}

void GameWorld::runInfoScript(const DialogInfo& in, uint32_t speaker) {
    rt_.runResultScript(in.beginScript, speaker, "INFO " + name(in.formId) + " (a mano)");
    rt_.runResultScript(in.endScript, speaker, "INFO " + name(in.formId) + " (a mano, al acabar)");
}

}  // namespace f3
