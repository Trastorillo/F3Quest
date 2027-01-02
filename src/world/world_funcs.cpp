// Funciones de guion del mundo que no están en GameWorld::call (game_world.cpp): una tabla por nombre.
// Los nombres son los públicos del GECK.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "world/effects.h"
#include "world/game_world.h"
#include "world/player_stats.h"
#include "world/script_edits.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
constexpr double kDeg = 57.29577951308232;
constexpr uint32_t kPlayer = QuestRuntime::kPlayerRef;

}  // namespace

struct WorldFuncs {
    using R = GameWorld::RefState;
    // Una llamada: el mundo, sus argumentos, sobre quién (t) y su estado (T, puede ser nulo)
    struct Call {
        GameWorld& w;
        const ScriptCall& c;
        uint32_t t;
        R* T;
        uint32_t form(size_t i) const { return i < c.args.size() ? c.args[i].form : 0; }
        double num(size_t i) const { return i < c.args.size() ? c.args[i].num : 0.0; }
        bool on(size_t i) const { return num(i) != 0; }
        ActorHooks& actors() const { return *w.hooks_.actors; }
        CombatHooks& combat() const { return *w.hooks_.combat; }
        int axis() const {
            int a = int(num(0)) | 0x20;
            return a == 'x' ? 0 : a == 'y' ? 1 : 2;
        }
        bool subs(uint32_t id, std::vector<SubRecord>& out, std::vector<uint8_t>& scratch) const {
            const Record* r = id ? w.esm_.byFormId(id) : nullptr;
            return r && w.esm_.subRecords(*r, out, scratch);
        }
    };
    using Fn = double (*)(const Call&);

    static void moved(const Call& k) {
        if (k.t == kPlayer) k.w.view_.movePlayer(k.T->cell, k.w.cellName(k.T->cell), k.T->pos, k.T->rot[2]);
        else if (k.w.here(*k.T)) k.w.view_.moveRef(k.t, k.T->pos, k.T->rot);
        if (k.w.trade && !k.w.visiting_ && !k.T->actor) k.w.trade->refMoved(k.t);
    }
    static void toggle(std::set<uint32_t>& s, uint32_t id, bool on) {
        if (on) s.insert(id);
        else s.erase(id);
    }
    static uint32_t heldWeapon(const Call& k) {
        for (uint32_t it : k.actors().equipped(k.t))
            if (const Record* r = k.w.esm_.byFormId(it); r && r->type == fourcc("WEAP")) return it;
        return 0;
    }
    static double disposition(const Call& k) {
        const uint32_t other = k.form(0) ? k.form(0) : kPlayer;
        const int rel = k.w.reaction(k.t, other);
        double d = 50 + (rel == 1 ? -50 : rel == 2 ? 30 : rel == 3 ? 20 : 0);
        if (other == kPlayer) {
            d += (k.actors().getAV(kPlayer, av::Charisma) - 5) * 2;
            if (auto it = k.w.x_.disposition.find(k.t); it != k.w.x_.disposition.end()) d += it->second;
        }
        return std::clamp(d, 0.0, 100.0);
    }
    static const std::unordered_map<std::string, Fn>& table();
};

#define FN(expr) [](const Call& k) -> double { return double(expr); }
#define DO(...) [](const Call& k) -> double { __VA_ARGS__; return 0; }
#define NOOP [](const Call&) -> double { return 0; }
#define CRIME(n) {n, [](const Call& k) -> double { return k.w.crimeFunction(n, k.t, k.form(0), k.form(1), k.num(0), k.num(1)); }}

const std::unordered_map<std::string, WorldFuncs::Fn>& WorldFuncs::table() {
    static const std::unordered_map<std::string, Fn> all = {
        // ---- sitio
        {"GetPos", FN(k.T ? k.T->pos[k.axis()] : 0)},
        {"SetPos", DO(if (k.T) { k.T->pos[k.axis()] = float(k.num(1)); moved(k); })},
        {"GetAngle", FN(k.T ? k.T->rot[k.axis()] * kDeg : 0)},
        {"SetAngle", DO(if (k.T) { k.T->rot[k.axis()] = float(k.num(1) / kDeg); moved(k); })},
        {"PlaceLeveledActorAtMe", FN(k.w.placeAtMe(k.t, k.form(0), 1))},
        {"HasLoaded3D", FN(k.T && k.T->enabled && k.w.here(*k.T))},
        {"Exists", FN(k.T && !k.w.x_.deleted.count(k.t))},
        {"MarkForDelete", DO(if (k.T && k.t != kPlayer) { k.w.x_.deleted.insert(k.t); k.w.setEnabled(k.t, false); })},
        {"RemoveMe", DO(
            // Un objeto con guion se quita de donde esté: del suelo o de quien lo lleva (y pasa a otro si se dice)
            if (k.T) {
                if (k.form(0)) k.actors().addItem(k.form(0), k.T->base, 1, true);
                if (!k.T->enabled && k.actors().itemCount(kPlayer, k.T->base) > 0)
                    k.actors().removeItem(kPlayer, k.T->base, 1, true);
                k.w.setEnabled(k.t, false);
            })},
        {"GetInCellParam", [](const Call& k) -> double {  // celda, referencia
            R* r = k.w.ref(k.form(1));
            return r && (k.w.cellOf(*r) == k.form(0) || r->cell == k.form(0));
        }},
        {"GetInZone", FN(k.T && k.w.zoneOf(*k.T) == k.form(0))},
        {"GetParentRef", FN(k.T ? k.T->enableParent : 0)},
        {"GetLineOfSight", [](const Call& k) -> double {
            R* o = k.w.ref(k.form(0));
            return k.T && o && k.w.sameSpace(*k.T, *o) && k.combat().lineOfSight(k.t, o->ref);
        }},
        {"IsActor", FN(k.T && k.T->actor)},
        // Con un grupo, solo si es ese el que se mueve; sin él, cualquiera
        {"IsAnimPlaying", FN(k.w.animPlaying(k.t, k.c.args.empty() ? -1 : int(k.num(0))))},
        {"IsIdlePlaying", FN(k.w.animUntil_.count(k.t) && k.w.animUntil_[k.t] > k.w.time_)},
        {"IsLastIdlePlayed", FN(k.w.lastIdle_.count(k.t) && k.w.lastIdle_[k.t] == k.w.name(k.form(0)))},
        {"IsCurrentFurnitureRef", FN(k.T && k.T->sittingOn && k.T->sittingOn == k.form(0))},
        {"IsCurrentFurnitureObj", [](const Call& k) -> double {
            if (k.w.seatAsk_.who == k.t && k.t) return k.w.formIs(k.w.seatAsk_.base, k.form(0));
            R* f = k.T && k.T->sittingOn ? k.w.ref(k.T->sittingOn) : nullptr;
            return f && k.w.formIs(f->base, k.form(0));
        }},
        // Lo que está comiendo o bebiendo, mientras se le busca gesto
        {"GetIsUsedItem", FN(k.w.mannerAsk_.who == k.t && k.w.mannerAsk_.item && k.w.formIs(k.w.mannerAsk_.item, k.form(0)))},
        {"GetIsUsedItemType", [](const Call& k) -> double {
            const Record* r = k.w.mannerAsk_.who == k.t && k.w.mannerAsk_.item ? k.w.esm_.byFormId(k.w.mannerAsk_.item) : nullptr;
            return r && ((r->type == fourcc("ALCH") && k.num(0) == 47) || (r->type == fourcc("INGR") && k.num(0) == 29));
        }},
        // El jugador cuando duerme; los demás, tumbados en una cama (Mister Sandman lo mira)
        {"GetSleeping", [](const Call& k) -> double {
            if (k.t == kPlayer) return k.w.sleeping_ ? 3 : 0;
            return k.w.sitState(k.t, true);
        }},
        // ---- personajes
        {"SetUnconscious", DO(toggle(k.w.x_.unconscious, k.t, k.on(0)); if (k.on(0)) k.combat().stopCombat(k.t))},
        {"GetUnconscious", FN(k.w.x_.unconscious.count(k.t))},
        {"SetEssential", DO(k.w.x_.essential[k.form(0)] = k.on(1))},  // SetEssential base 0/1
        {"IsEssential", FN(k.w.isEssential(k.t))},
        {"SetGhost", DO(toggle(k.w.x_.ghosts, k.t, k.on(0)))},
        {"GetIsGhost", FN(k.w.x_.ghosts.count(k.t))},
        {"SetPlayerTeammate", DO(toggle(k.w.x_.teammates, k.t, k.on(0)); k.w.teammateChanged(k.t, k.on(0)))},
        {"GetPlayerTeammate", FN(k.w.x_.teammates.count(k.t))},
        {"SetFactionRank", DO(
            if (k.T) {
                if (k.num(1) < 0) k.T->factions.erase(k.form(0));
                else k.T->factions[k.form(0)] = int(k.num(1));
            })},
        {"SetFactionReaction", DO(
            k.w.x_.relations[k.form(0)][k.form(1)] = k.num(2) < 0 ? 1 : 2)},
        {"GetFactionCombatReaction", FN(k.w.reaction(k.t, k.form(0) ? k.form(0) : kPlayer))},
        {"GetFactionRelation", FN(k.w.reaction(k.t, k.form(0) ? k.form(0) : kPlayer))},
        {"HasFriendDisposition", FN(disposition(k) >= 50)},
        {"GetDisposition", FN(disposition(k))},
        {"ModDisposition", DO(k.w.x_.disposition[k.t] += int(k.num(1)))},
        {"GetPermanentActorValue", FN(k.actors().getPermanentAV(k.t, int(k.num(0))))},
        {"ResetHealth", DO(k.actors().resetHealth(k.t))},
        {"GetIsCreatureType", [](const Call& k) -> double {  // CREA DATA, primer byte
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (k.T && k.T->creature && k.subs(k.T->base, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("DATA") && s.size >= 1) return s.data[0] == int(k.num(0));
            return 0;
        }},
        {"IsSneaking", FN(k.t == kPlayer && k.w.sneaking_)},
        // Agua y tiempo: los da la vista cada fotograma (GameWorld::setPlayerEnv). Solo el jugador nada.
        {"IsSwimming", FN(k.t == kPlayer && k.w.env_.swimming)},
        {"IsInDangerousWater", FN(k.t == kPlayer && k.w.env_.inWater && k.w.env_.dangerousWater)},
        {"IsRaining", FN(k.w.env_.raining)},
        // FadeSFX segundos: los efectos se apagan en esos segundos (lo usa el final, MQ11). Vuelven al cambiar de
        // celda.
        {"FadeSFX", DO(k.w.sfxFade_ = true; k.w.sfxFadeOut_ = true; k.w.sfxFadeSeconds_ = float(k.num(0)))},
        // IsMoving: 1 adelante (aquí no se distingue hacia dónde); IsRunning: más deprisa que andando. Los
        // personajes, por lo que andan con sus paquetes; el jugador, por la vista.
        {"IsMoving", [](const Call& k) -> double {
            if (k.t == kPlayer) return k.w.env_.speed > 10 ? 1 : 0;
            auto it = k.w.walkers_.find(k.t);
            return it != k.w.walkers_.end() && it->second.speed > 0 ? 1 : 0;
        }},
        // Lo que está cogiendo, mientras se le busca gesto
        {"GetUsedItemActivate", FN(k.w.mannerAsk_.who == k.t && k.w.mannerAsk_.grab)},
        {"GetUsedItemLevel", FN(k.w.mannerAsk_.who == k.t ? k.w.mannerAsk_.level : 0)},
        {"IsRunning", [](const Call& k) -> double {
            if (k.t == kPlayer) return k.w.env_.running ? 1 : 0;
            auto it = k.w.walkers_.find(k.t);
            return it != k.w.walkers_.end() && it->second.speed > 150 ? 1 : 0;
        }},
        {"GetForceSneak", FN(k.w.x_.forceSneak)},
        {"SetForceSneak", DO(if (k.t == kPlayer) k.w.x_.forceSneak = k.on(0))},
        {"IsWeaponOut", FN(k.combat().isInCombat(k.t) || (k.t == kPlayer && k.w.playerWeapon()))},
        {"GetIsAlerted", FN(k.combat().isInCombat(k.t) || (k.w.mannerAsk_.who == k.t && k.t && k.combat().alerted(k.t)))},
        {"GetCurrentAIPackage", [](const Call& k) -> double {
            // Los guiones solo distinguen: 4 dormir, 5 combate, 6 diálogo
            if (k.w.mannerAsk_.who == k.t && k.t && k.w.mannerAsk_.talk) return 6;
            if (k.combat().isInCombat(k.t)) return 5;
            const GameWorld::Package* p = k.T ? k.w.package(k.T->current) : nullptr;
            if (!p) return -1;
            if (p->type == 15) return k.T->packageDone ? 0 : 6;
            return p->type == 4 ? 4 : 0;
        }},
        {"GetCurrentAIProcedure", [](const Call& k) -> double {
            // 0 ir, 3 esperar, 4 diálogo, 7 vagar, 8 dormir, 10 comer, 11 seguir, 12 escoltar, 13 combate, 16 huir
            if (k.w.mannerAsk_.who == k.t && k.t && k.w.mannerAsk_.cower) return 16;
            if (k.combat().isInCombat(k.t)) return 13;
            if (k.w.mannerAsk_.who == k.t && k.t && (k.w.mannerAsk_.talk || k.w.mannerAsk_.eat)) return k.w.mannerAsk_.talk ? 4 : 10;
            const GameWorld::Package* p = k.T ? k.w.package(k.T->current) : nullptr;
            if (!p) return 3;
            static const int proc[17] = {3, 11, 12, 10, 8, 7, 0, 11, 3, 3, 0, 3, 7, 0, 3, 4, 3};
            return p->type < 17 ? proc[p->type] : 3;
        }},
        {"ResetAI", DO(
            if (k.T) {
                k.combat().stopCombat(k.t);
                k.T->current = 0;
                k.T->packageDone = false;
                k.w.evaluatePackage(k.t);
            })},
        {"SetCombatStyle", DO(k.w.x_.combatStyle[k.t] = k.form(0))},
        {"SendAssaultAlarm", [](const Call& k) -> double {
            // El jugador ha atacado a este (o a su facción): los suyos que están cerca van a por él
            R* v = k.form(0) ? k.w.ref(k.form(0)) : k.T;
            const uint32_t faction = v ? 0 : k.form(0);
            const std::vector<uint32_t> list = k.w.actors_;
            for (uint32_t id : list) {
                R* a = k.w.ref(id);
                if (!a || !a->enabled || !k.w.here(*a) || k.combat().isDead(id) || k.w.x_.teammates.count(id)) continue;
                bool same = v ? v->ref == id : a->factions.count(faction) != 0;
                if (v)
                    for (const auto& [f, rank] : v->factions) same = same || a->factions.count(f);
                if (same) k.combat().startCombat(id, kPlayer);
            }
            return 0;
        }},
        {"FireWeapon", DO(k.combat().fireWeapon(k.t, k.form(0), 0))},
        {"UseWeapon", [](const Call& k) -> double {
            k.w.useWeaponAt(k.t, k.form(0), k.form(2), int(k.num(3)));
            return 0;
        }},
        {"IsKiller", FN(k.w.killedBy_.count(k.t) && k.w.killedBy_[k.t] == k.form(0))},
        {"SetActorFullName", DO(k.w.setFullName(k.T ? k.T->base : k.t, k.form(0)))},
        {"SetCellFullName", DO(k.w.setFullName(k.form(0), k.form(1)))},
        {"SetCriticalStage", DO(  // 2 y 4: desintegrado o fundido, el cuerpo desaparece
            if (k.T && (k.num(0) == 2 || k.num(0) == 4)) k.w.setEnabled(k.t, false))},
        {"GetPCIsRace", FN(k.w.playerRace() == k.form(0))},
        {"GetLevel", FN(k.actors().level(k.t))},
        {"GetXPForNextLevel", FN(k.actors().xpForNextLevel())},
        {"GetArmorRating", FN(k.actors().getAV(k.t, av::DamageResist))},
        {"GetRadiationLevel", FN(k.actors().getAV(k.t, av::RadiationRads))},
        {"GetIsAlignment", [](const Call& k) -> double {
            // 0 bueno, 1 neutral, 2 malo, 3 muy bueno, 4 muy malo
            const double v = k.actors().getAV(k.t, av::Karma);
            const int is = v >= 750 ? 3 : v >= 250 ? 0 : v > -250 ? 1 : v > -750 ? 2 : 4, a = int(k.num(0));
            return is == a || (a == 0 && is == 3) || (a == 2 && is == 4);
        }},
        // ---- ventajas y magia
        {"AddPerk", DO(k.actors().addPerk(k.form(0)))},
        {"RemovePerk", DO(k.actors().removePerk(k.form(0)))},
        {"AddSpell", DO(k.actors().addSpell(k.t, k.form(0)))},
        {"RemoveSpell", DO(k.actors().removeSpell(k.t, k.form(0)))},
        {"IsSpellTarget", FN(k.actors().hasSpell(k.t, k.form(0)))},
        {"CastImmediateOnSelf", DO(k.actors().castOnSelf(k.t, k.form(0)))},
        {"Dispel", DO(k.actors().dispel(k.t, k.form(0)))},
        {"HasMagicEffect", FN(k.actors().hasMagicEffect(k.t, k.form(0)))},
        {"AddSpecialPoints", DO(k.w.openHookMenu(GameMenu::kSpecialBook, -int(k.num(0)), "S.P.E.C.I.A.L.", ""))},
        {"AddTagSkills", DO(k.w.openHookMenu(GameMenu::kTagSkills, -int(k.num(0)), "SKILLS", ""))},
        // ---- objetos
        {"SetQuestObject", DO(toggle(k.w.x_.questItems, k.form(0), k.on(1)))},
        {"RemoveNote", DO(k.actors().removeNote(k.form(0)))},
        {"ResetInventory", DO(k.actors().resetInventory(k.t))},
        {"SetItemValue", DO(k.w.x_.itemValue[k.form(0)] = int(k.num(1)))},
        {"GetWeaponHealthPerc", [](const Call& k) -> double {
            const uint32_t w = heldWeapon(k);
            return w ? k.actors().itemCondition(k.t, w) * 100 : 100;
        }},
        {"GetWeaponAnimType", [](const Call& k) -> double {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            for (uint32_t it : k.actors().equipped(k.t))
                if (const Record* r = k.w.esm_.byFormId(it); r && r->type == fourcc("WEAP") && k.subs(it, subs, scratch))
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("DNAM") && s.size >= 4) return weaponAnimGroup(rd32(s.data) & 0xFF);
            return weaponAnimGroup(0);  // los puños
        }},
        {"IsWeaponInList", [](const Call& k) -> double {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (!k.subs(k.form(0), subs, scratch)) return 0;
            for (uint32_t it : k.actors().equipped(k.t))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("LNAM") && s.size >= 4 && rd32(s.data) == it) return 1;
            return 0;
        }},
        // ---- funciones de los DLC (src/script/opcodes_table.inc, marcadas "DLC:")
        {"Abs", FN(std::fabs(k.num(0)))},
        // Sin en grados; con un 1 detrás es el arcoseno (así lo usa Broken Steel)
        {"Sin", FN(k.on(1) ? std::asin(std::clamp(k.num(0), -1.0, 1.0)) * kDeg : std::sin(k.num(0) / kDeg))},
        {"AddFormToFormList", DO({
            addToFormList(k.form(0), k.form(1));
        })},
        {"GetActorFactionPlayerEnemy", FN(k.w.reaction(k.t, kPlayer) == 1)},
        {"ClearDestruction", DO(k.w.repairObject(k.t))},
        {"GetAnimAction", NOOP},          // sin animaciones de acción del jugador todavía: 0
        {"Rotate", NOOP},                 // giro continuo de un objeto (solo un guion de prueba de Zeta)
        {"SetActorAlpha", NOOP},          // transparencia de un personaje (teletransporte de Zeta): solo se ve
        {"TriggerHitShader", NOOP},       // sacudida de pantalla (cañones de Anchorage): solo se ve
        {"SetActorsAI", DO(toggle(k.w.x_.noAi, k.t, !k.on(0)))},  // para la IA de ese personaje, como esté
        {"SetWeaponHealthPerc", DO({
            if (uint32_t w = heldWeapon(k)) k.actors().setItemCondition(k.t, w, float(std::clamp(k.num(0) / 100, 0.0, 1.0)));
        })},
        // lista, objeto, nivel, cuántos (y su estado, que solo importa en armas y armaduras)
        {"AddItemToLeveledList", DO(addToLeveledList(k.form(0), k.form(1), int(k.num(2)), int(k.num(3))))},
        {"RemapWaterType", DO(remapWater(k.form(0), k.form(1)))},  // el agua purificada de Broken Steel
        {"OpenTeammateContainer", DO(k.w.openHookMenu(GameMenu::kContainer, int(k.t), k.w.refName(k.t), ""))},
        {"ShowBarterMenu", DO(k.w.openHookMenu(GameMenu::kBarter, int(k.t), "BARTER", "Not available yet."))},
        {"ShowRepairMenu", DO(k.w.openHookMenu(GameMenu::kRepair, int(k.t), "REPAIR", "Not available yet."))},
        {"ShowBarberMenu", DO(k.w.openHookMenu(GameMenu::kRace, 2, "BARBER", ""))},
        {"ShowPlasticSurgeonMenu", DO(k.w.openHookMenu(GameMenu::kRace, 1, "SURGERY", ""))},
        {"SetMerchantContainer", DO(k.w.x_.merchantBox[k.t] = k.form(0))},
        {"GetOffersServicesNow", FN(k.w.merchantBox(k.t))},
        {"SetOwnership", DO(k.w.x_.owner[k.t] = k.form(0) ? k.form(0) : 0x7)},
        {"ClearOwnership", DO(k.w.x_.owner[k.t] = 0)},
        {"IsOwner", [](const Call& k) -> double {
            auto it = k.w.x_.owner.find(k.t);
            const uint32_t o = it != k.w.x_.owner.end() ? it->second : k.T ? k.T->ownerForm : 0;
            const uint32_t who = k.form(0) ? k.form(0) : 0x7;
            if (!o) return 0;
            if (o == who || ((who == 0x7 || who == kPlayer) && (o == 0x7 || k.w.factionRank(kPlayer, o) >= 0))) return 1;
            R* r = k.w.ref(who);
            return r && (r->base == o || r->factions.count(o));
        }},
        {"GetIsLockBroken", FN(k.w.jammed(k.t))},
        {"ScriptEffectElapsedSeconds", FN(k.w.effectSeconds_)},
        // ---- radio
        {"SetBroadcastState", DO(k.w.x_.broadcast[k.t] = k.on(0))},
        {"StartRadioConversation", DO(k.w.radioTopic(k.t, k.form(0)))},
        // Solo hace que el Pip-Boy mire otra vez qué emisoras llegan, y aquí se mira siempre. No empieza de nuevo la que suena:
        // Operation: Anchorage y The Pitt lo llaman al poco de salir del refugio, y dejaba a GNR con la tanda de canciones a medias
        {"ForceRadioStationUpdate", NOOP},
        {"PipBoyRadioOff", DO(k.w.tune(0))},
        // Encender (enable, on, 1), apagar (disable, off, 0) o cambiar de emisora (tune: solo si ya está encendida)
        {"PipboyRadio", [](const Call& k) -> double {
            std::string what = k.c.args.empty() ? std::string() : k.c.args[0].str;
            for (char& ch : what) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            const uint32_t to = k.form(1);
            if (what == "disable" || what == "off" || what[0] == '0') k.w.tune(0);
            else if (to && (what != "tune" || k.w.x_.station)) k.w.tune(to);
            return 0;
        }},
        // SetNPCRadio encendida emisora: el personaje suena como una radio de esa emisora (GNRBroadcastEffect)
        {"SetNPCRadio", DO(if (k.on(0) && k.form(1)) k.w.npcRadio_[k.t] = k.form(1); else k.w.npcRadio_.erase(k.t))},
        {"GetLockLevel", FN(k.w.lockLevel(k.t))},
        {"SetDestroyed", DO(toggle(k.w.x_.destroyed, k.t, k.on(0)))},
        {"DamageObject", DO(k.w.damageObject(k.t, float(k.num(0))))},
        {"GetDestroyed", FN(k.w.x_.destroyed.count(k.t))},
        {"GetDestructionStage", FN(k.w.destructionStage(k.t))},
        // ---- misiones, mapa y tiempo
        {"GetQuestCompleted", FN(k.w.rt_.completed(k.form(0)))},
        {"SetQuestDelay", DO(k.w.rt_.setDelay(k.form(0), float(k.num(1))))},
        {"ResetQuest", DO(k.w.rt_.resetQuest(k.form(0)))},
        {"AddTopic", DO(k.w.knownTopics_.insert(k.form(0)))},
        {"StartConversation", DO(
            const uint32_t who = k.form(0);
            const uint32_t topic = k.form(1);
            if (who == kPlayer) k.w.startConversation(k.t, topic);
            else if (k.t == kPlayer) k.w.startConversation(who, topic);
            else k.w.converse(k.t, who, topic))},
        {"ShowMap", DO(  // ShowMap marcador [se puede viajar]
            int& s = k.w.x_.mapMarkers[k.form(0)];
            s = std::max(s, k.on(1) ? 2 : 1);
            k.w.log("  en el mapa: " + k.w.name(k.form(0))))},
        {"ShowAllMapMarkers", DO(
            for (const GameWorld::MapMarker& m : k.w.mapMarkers(true)) k.w.x_.mapMarkers[m.ref] = std::max(m.state, 1))},
        {"GetMapMarkerVisible", [](const Call& k) -> double {
            auto it = k.w.x_.mapMarkers.find(k.form(0) ? k.form(0) : k.t);
            return it != k.w.x_.mapMarkers.end() && it->second > 0;
        }},
        {"EnableFastTravel", DO(k.w.x_.canTravel = k.c.args.empty() || k.on(0))},
        {"GetDayOfWeek", [](const Call& k) -> double {
            GameWorld::Package p;
            for (p.weekDay = 0; p.weekDay < 7; ++p.weekDay)
                if (k.w.scheduleOk(p)) return p.weekDay;
            return 0;
        }},
        {"IsTimePassing", [](const Call&) -> double { return 1; }},
        {"SetPCSleepHours", DO(k.w.x_.sleepHours = k.num(0))},
        {"GetPCSleepHours", FN(k.w.x_.sleepHours)},
        {"IsPCSleeping", FN(k.w.sleeping_)},
        {"SetPCCanUsePowerArmor", DO(k.w.x_.powerArmor = k.on(0))},
        {"GetGameSetting", FN(k.c.args.empty() ? 0 : k.actors().gameSetting(k.c.args[0].str, 0))},
        // El menú de hablar (1009) está puesto durante toda la conversación, también con una frase sonando
        {"MenuMode", FN(k.w.mannerAsk_.who && !k.c.args.empty() && k.num(0) == 1009 ? k.w.conversation_ != 0 : k.w.menuOpen())},
        {"SetZoneRespawns", DO(k.w.x_.zoneRespawns[k.form(0)] = k.on(1))},
        {"ResetInterior", DO(k.w.x_.cellLeft[k.form(0)] = -1000)},
        {"PlayMusic", DO(k.w.view_.playMusic(k.form(0)))},
        {"ExitGame", DO(k.w.exitGame())},
        // Salvo para elegir cómo se sienta: las de primera persona solo mueven los brazos, y aquí se ve el cuerpo entero
        {"IsPC1stPerson", [](const Call& k) -> double { return k.w.seatAsk_.who == QuestRuntime::kPlayerRef ? 0 : 1; }},
        {"Tan", FN(std::tan(k.num(0) / kDeg))},
        // ---- combate (CombatHooks: V.A.T.S., partes del cuerpo, empujones, cenizas, minas)
        {"GetVATSMode", FN(k.combat().vatsMode())},
        {"SetVATSTarget", DO(k.combat().setVatsTarget(k.t, k.c.args.empty() || k.on(0)))},
        {"IsLimbGone", FN(k.combat().isLimbGone(k.t, int(k.num(0))))},
        {"GetHitLocation", FN(k.w.mannerAsk_.who == k.t && k.t ? k.w.mannerAsk_.hit : k.combat().hitLocation(k.t))},
        {"GetKillingBlowLimb", FN(k.combat().killingBlowLimb(k.t))},
        {"PushActorAway", DO(k.combat().pushActorAway(k.form(0), k.t, float(k.num(1))))},
        {"AttachAshPile", DO(k.combat().attachAshPile(k.t, k.form(0)))},
        {"DisableAllMines", DO(k.combat().disableAllMines(k.t))},
        // ---- delitos, sigilo y las ventajas Mister Sandman y Caníbal (el personaje: character_crime.cpp)
        CRIME("IgnoreCrime"),
        CRIME("CreateDetectionEvent"),
        CRIME("SetCellPublicFlag"),
        CRIME("SetCellOwnership"),
        {"GetTrespassWarningLevel", FN(k.w.warnLevel_ >= 0 ? k.w.warnLevel_ : k.w.crimeFunction("GetTrespassWarningLevel", k.t, 0, 0, 0, 0))},
        CRIME("IsTrespassing"),
        CRIME("GetMinorCrimeCount"),
        CRIME("GetMajorCrimeCount"),
        CRIME("GetIgnoreCrime"),
        CRIME("StartMisterSandman"),
        CRIME("StartCannibal"),
        CRIME("GetSandman"),
        CRIME("GetCannibal"),
        CRIME("HasBeenEaten"),
        CRIME("ClearActorsFactionsPlayerEnemyFlag"),
        CRIME("ClearFactionPlayerEnemyFlag"),
        // ---- compañeros y grupos (companions.cpp)
        {"GetGroupMemberCount", FN(k.w.groupMemberCount(k.t))},
        {"GetGroupTargetCount", FN(k.w.groupTargetCount(k.t))},
        {"IsGreetingPlayer", FN(k.w.isGreetingPlayer(k.t))},
        {"Wait", DO(k.w.waitIn(k.t, k.form(0), true))},
        {"StopWaiting", DO(k.w.waitIn(k.t, k.form(0), false))},
        {"EnterTrigger", DO(k.w.enterTrigger(k.t, k.form(0)))},
        // ---- sin efecto aquí (cámara, mando, logros, efectos que no se pintan): se conocen y dan 0
        // ---- combate y cuerpo (CombatHooks): las frases de combate las usan en sus condiciones
        {"GetFriendHit", FN(k.combat().friendHits(k.t))},
        {"GetAttacked", FN(k.combat().attacked(k.t))},
        {"GetKnockedState", FN(k.combat().knockedState(k.t))},
        {"IsFacingUp", FN(k.combat().facingUp(k.t))},
        {"IsLeftUp", FN(k.combat().leftUp(k.t))},
        {"GetLastPlayerAction", FN(k.combat().playerAction(nullptr))},
        {"IsPlayerActionActive", [](const Call& k) -> double {
            bool active = false;
            const int a = k.combat().playerAction(&active);
            return active && a == int(k.num(0));
        }},
        {"TriggerScreenBlood", DO(k.combat().screenBlood(int(k.num(0))))},
        {"SetRumble", DO(k.combat().rumble(float(std::clamp(k.num(0), 0.0, 1.0)), float(std::max(0.05, k.num(1)))))},
        // ---- diálogo
        {"GetDialogueEmotion", [](const Call& k) -> double {
            // Al buscarle gesto cuenta la de lo último que ha dicho, también si ahora escucha: solo la cambia quien habla
            auto it = k.w.speaking_.find(k.t);
            return it != k.w.speaking_.end() && (k.w.time_ < it->second.until || k.w.mannerAsk_.who == k.t) ? it->second.emotion : 0;
        }},
        {"GetDialogueEmotionValue", [](const Call& k) -> double {
            auto it = k.w.speaking_.find(k.t);
            return it != k.w.speaking_.end() && k.w.time_ < it->second.until ? it->second.value : 0;
        }},
        {"IsActorTalkingThroughActivator", [](const Call& k) -> double {
            auto it = k.w.speaking_.find(k.t);
            return k.w.through_.count(k.t) ||
                   (it != k.w.speaking_.end() && k.w.time_ < it->second.until && it->second.throughActivator);
        }},
        // ---- mundo
        {"IsPlayerMovingIntoNewSpace", FN(!k.w.cellReady_)},  // cargando la celda nueva
        {"IsWin32", FN(1)},                                    // los datos son los de PC
        {"IsGoreDisabled", FN(0)},
        {"StopLook", DO(if (k.w.looking_.erase(k.t)) k.w.log("  " + k.w.name(k.t) + " deja de mirar"))},
        {"KillQuestUpdates", DO(k.w.killUpdatesAt_ = k.w.time_)},
        {"SetLastExtDoorActivated", DO(k.w.lastExtDoor_ = k.form(0) ? k.form(0) : k.t)},
        {"PlayMagicShaderVisuals", DO(if (k.t && k.form(0)) k.w.view_.magicShader(k.t, k.form(0), true, float(k.num(1))))},
        {"StopMagicShaderVisuals", DO(if (k.t && k.form(0)) k.w.view_.magicShader(k.t, k.form(0), false, 0))},
        {"SetNoActivationSound", DO(k.w.noActivationSound_.insert(k.t))},
        {"ClearNoActivationSound", DO(k.w.noActivationSound_.erase(k.t))},
        {"SetLocationSpecificLoadScreensOnly", DO(k.w.placeScreensOnly_ = k.num(0) != 0)},  // load_screens.h
        {"ForceTerminalBack", DO(k.w.termBack_ = true)},  // al menú anterior del terminal; en el primero, lo deja
        // ---- sin efecto aquí (logros, efectos que no se pintan, uso mínimo de la IA): se conocen y dan 0
        {"AddAchievement", NOOP},
        {"AutoDisplayObjectives", NOOP},
        {"SetMinimalUse", NOOP},
        {"ShowTutorialMenu", NOOP},
    };
    return all;
}

#undef FN
#undef DO
#undef NOOP
#undef CRIME

void GameWorld::setFullName(uint32_t id, uint32_t mesg) {
    const Record* r = esm_.byFormId(mesg);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!id || !r || !esm_.subRecords(*r, subs, scratch)) return;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("FULL")) x_.names[id] = textOf(std::string(reinterpret_cast<const char*>(s.data), s.size));
}

bool GameWorld::callMore(const std::string& f, const ScriptCall& c, uint32_t t, RefState* T, double& out) {
    const auto& all = WorldFuncs::table();
    auto it = all.find(f);
    if (it == all.end()) return false;
    out = it->second(WorldFuncs::Call{*this, c, t, T});
    return true;
}

}  // namespace f3
