// Empezar fuera del Refugio 101: lo de dentro se cuenta por escrito, y el jugador hace su personaje con los menús de siempre a la puerta,
// ya en el Yermo. La partida queda como si se hubiera jugado: las etapas las ponen los guiones del juego, sin vídeos ni avisos. Si es
// para una campaña (campaign.h), se puede abrir antes de la ficha: cada uno hace la suya mientras hablan, y va saliendo al acabar
#include "world/game_world.h"
#include "world/help_signal.h"

namespace f3 {
namespace {

constexpr const char* kStory =
    "Vault 101, 2277.\n\nYour mother died the day you were born. Your father, James, brought you up in Vault 101, the place no one ever enters and no one ever leaves.\n\n"
    "You learned to walk there. On your tenth birthday you got your Pip-Boy and your first BB gun. At sixteen you sat the G.O.A.T. with the rest of your class.\n\n"
    "Last night your father opened the Vault and left without a word. The Overseer blames you. Jonas is dead, and your friend Amata woke you up just in time to run.\n\n"
    "The great door has closed behind you. Somewhere in the Capital Wasteland is your father. But first: who are you?";
constexpr const char* kInvite = "Invite friends first";

// Lo que en el Refugio se ve, se oye o se pregunta: aquí no pasa
bool onStage(const std::string& f) {
    static const std::set<std::string> all = {"PlayBink", "GetPlayerName", "ShowNameMenu", "ShowRaceMenu", "ShowMessage", "ShowWarning", "Autosave", "ForceSave", "Say", "SayTo", "Look",
        "ApplyImageSpaceModifier", "RemoveImageSpaceModifier", "TriggerScreenBlood", "PlaySound", "PlaySound3D", "AddAchievement", "AddScriptPackage", "RemoveScriptPackage",
        "DisablePlayerControls", "SetSPECIALPoints", "SetTagSkills", "ShowSPECIALBookMenu", "Ssbmp", "ShowTagSkillsMenu"};
    return all.count(f) != 0;
}

}  // namespace

bool GameWorld::mutedCall(const std::string& f, uint32_t target) const { return onStage(f) || (f == "MoveTo" && target == QuestRuntime::kPlayerRef); }

bool GameWorld::newGameOutside() {
    const Record* door = esm_.byEditorId("Vault101CaveDoorInterior");
    const RefState* s = door ? ref(door->formId) : nullptr;
    if (!s || !s->teleport || !ref(s->teleport)) return log("partida nueva: no está la puerta del Refugio"), false;
    ++loads_;
    vertibirds = {}, pcBase = 0, campaign = {};
    playerName_.clear();
    setCell(player(), s->cell);
    rt_.newGame();
    untold_ = true;
    // Lo que queda de cada misión: los cinco capítulos del Refugio, por el final de cada uno
    const std::pair<const char*, std::vector<uint16_t>> story[] = {{"CG00", {100}}, {"CG01", {90, 100}}, {"CG02", {10, 95, 100}}, {"CG03", {90, 100}}, {"CG04", {2, 4, 8, 10, 60, 80, 120, 150}}};
    for (const auto& [edid, stages] : story)
        if (const Quest* q = db_.questByEdid(edid))
            for (uint16_t n : stages) rt_.setStage(q->formId, n);
    untold_ = false;
    crossDoor(door->formId);
    if (const Quest* q = db_.questByEdid("CG04")) rt_.setStage(q->formId, 200);  // y de aquí en adelante, como siempre
    controls_ = pipBoyControls_ = fightControls_ = true;
    skip_ = kSkipStart;
    return true;
}

void GameWorld::runSkip() {
    switch (skip_) {
        case kSkipStart:  // una vuelta, para saber si hay con quién jugar (inviteFriends)
            skip_ = kSkipStory;
            return;
        case kSkipStory: {
            std::vector<std::string> buttons = {help_text::kCreate};
            if (inviteFriends) buttons.push_back(kInvite);
            const auto chosen = [this](int i) {
                skip_ = kSkipWait;
                if (i == 1 && inviteFriends) inviteFriends();
            };
            if (ask(kStory, buttons, chosen)) skip_ = kSkipAsked;
            return;
        }
        case kSkipAsked:  // se ha cerrado sin contestar
        case kSkipWait:
            if (inviting && inviting()) return;  // que se vea el código antes de taparlo
            skip_ = kSkipMake, making_ = 0;
            return;
        case kSkipMake:
            if (making_ >= 0) runMaking();
            if (making_ >= 0) return;
            skip_ = kSkipNo;
            untold_ = true;
            if (const Quest* q = db_.questByEdid("CG00")) rt_.setStage(q->formId, 65), rt_.stopQuest(q->formId);  // su padre se le parece
            untold_ = false;
            autosavePending_ = true;
            return;
        default: return;
    }
}

}  // namespace f3
