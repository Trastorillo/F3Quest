// Lo que el mundo hace para los sistemas del jugador: lo que piden sus menús (WorldServices: mapa, esperar, comercio,
// cerraduras, terminales, soltar cosas), la radio, la radiación de las marcas, la experiencia por matar, los retos
// de Conversación y los guiones de los efectos de magia.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/cell.h"
#include "world/esm_text.h"
#include "world/game_world.h"
#include "world/help_signal.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
constexpr uint32_t kPlayer = QuestRuntime::kPlayerRef;
constexpr int kHealth = 16, kSpeech = 43, kCharisma = 8, kRads = 54;
constexpr uint32_t kRadiationMarker = 0x33;   // base de las marcas de radiación
constexpr uint32_t kRadioHello = 0x126;       // tema por el que empieza a emitir cada emisora
constexpr uint8_t kTermUnlocked = 0x2;        // TERM DNAM: no hay que piratearlo
enum MiscStat { kLocations = 1, kPeopleKilled = 2, kCreaturesKilled = 3, kLocksPicked = 4, kComputersHacked = 5, kSpeechWins = 12 };
const char* const kGrades[5] = {"VeryEasy", "Easy", "Average", "Hard", "VeryHard"};

int gradeOf(int level) { return std::clamp((level + 12) / 25, 0, 4); }

}  // namespace

// ------------------------------------------------------------------ lo que piden los menús

std::vector<WorldServices::Place> GameWorld::places() {
    std::vector<Place> out;
    for (const MapMarker& m : mapMarkers()) {
        Place p;
        p.ref = m.ref, p.name = m.name, p.type = m.type, p.state = m.state;
        std::memcpy(p.pos, m.pos, sizeof(p.pos));
        out.push_back(std::move(p));
    }
    return out;
}

bool GameWorld::playerOnMap(float pos[3], float& yaw) {
    const bool out = player().world != 0;
    // La flecha del mapa va con la cabeza: el giro del jugador es el del mando
    yaw = playerLookSet_ ? playerLook_ : player().rot[2];
    // Sin haber pisado aún la calle, por donde se saldría a ella
    if (!out && !x_.outsideWorld && targetAt(QuestRuntime::kPlayerRef, true, pos)) return false;
    std::memcpy(pos, out ? player().pos : x_.outsidePos, sizeof(x_.outsidePos));
    onMap(out ? player().world : x_.outsideWorld, pos);
    return out;
}

bool GameWorld::hasMap(uint32_t world) {
    if (auto it = hasMap_.find(world); it != hasMap_.end()) return it->second;
    const Record* r = world ? esm_.byFormId(world) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && r->type == fourcc("WRLD") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("ICON") && s.size > 1) return hasMap_[world] = true;
    return hasMap_[world] = false;
}

uint32_t GameWorld::mapWorld() {
    // Un mundo sin dibujo propio ni padre que se lo preste (la Ciudadela) enseña el del Yermo, como los interiores
    if (const uint32_t root = mapSpace(player().world).root; hasMap(root)) return root;
    const Record* y = esm_.byEditorId("Wasteland");
    return y ? y->formId : 0;
}

std::vector<WorldServices::Place> GameWorld::doors() {
    std::vector<Place> out;
    auto g = doorGraph().find(spaceOf(player()));
    if (g == doorGraph().end()) return out;
    for (const DoorLink& l : g->second) {
        const RefState* s = ref(l.door);
        if (!s || !s->enabled) continue;
        Place p;
        p.ref = l.door;
        const RefState* o = ref(l.other);
        p.name = placeName(o ? o->cell : l.toSpace);
        p.state = 2;
        std::memcpy(p.pos, s->pos, sizeof(p.pos));
        out.push_back(std::move(p));
    }
    return out;
}

bool GameWorld::targetAt(uint32_t id, bool worldMap, float pos[3]) {
    const RefState* s = ref(id);
    return s && pointAt(spaceOf(*s), s->pos, worldMap, pos);
}

// Dónde se señala un punto de un mundo o un interior: él mismo o, si está en otro sitio, la puerta que lleva a él. En el mapa
// grande, un interior sale en la última puerta de la calle del camino
bool GameWorld::pointAt(uint32_t space, const float at[3], bool worldMap, float pos[3]) {
    auto isWorld = [&](uint32_t form) {
        const Record* r = esm_.byFormId(form);
        return r && r->type == fourcc("WRLD");
    };
    const uint32_t here = spaceOf(player());
    std::memcpy(pos, at, 3 * sizeof(float));
    if (!worldMap) {
        if (space == here) return true;
        const std::vector<uint32_t>& route = doorRoute(here, space, player().pos);
        const RefState* s = route.empty() ? nullptr : ref(route.front());
        if (s) std::memcpy(pos, s->pos, sizeof(s->pos));
        return s != nullptr;
    }
    const uint32_t goal = mapWorld();
    if (isWorld(space) && mapSpace(space).root == goal) {
        onMap(space, pos);
        return true;
    }
    bool near = space == here;
    if (!near) {
        const std::vector<uint32_t>& route = doorRoute(here, space, player().pos);
        for (size_t i = route.size(); i-- > 0;)
            if (const RefState* s = ref(route[i]); s && s->world && mapSpace(s->world).root == goal) {
                std::memcpy(pos, s->pos, sizeof(s->pos));
                onMap(s->world, pos);
                return true;
            }
        near = !route.empty();
    }
    // Sin pisar la calle por el camino (los dos dentro del mismo edificio): donde está la flecha del jugador
    if (near && !isWorld(space) && x_.outsideWorld && mapSpace(x_.outsideWorld).root == goal) {
        std::memcpy(pos, x_.outsidePos, sizeof(x_.outsidePos));
        onMap(x_.outsideWorld, pos);
        return true;
    }
    // Aún no ha salido, o no hay camino: puerta a puerta desde el objetivo hasta la calle
    for (int i = 0; space && !isWorld(space) && i < 16; ++i) {
        const RefState* d = ref(doorBetween(space, goal, pos));
        const RefState* s = d && d->teleport ? ref(d->teleport) : nullptr;
        space = s ? spaceOf(*s) : 0;
        if (s) std::memcpy(pos, s->pos, sizeof(s->pos));
    }
    // Un mundo con otro mapa (Point Lookout, el Pitt) no tiene sitio en este; uno sin mapa (la Ciudadela) va en el del Yermo
    if (!isWorld(space) || (mapSpace(space).root != goal && hasMap(mapSpace(space).root))) return false;
    onMap(space, pos);
    return true;
}

// ------------------------------------------------------------------ niebla del mapa local y marcador

namespace {
// Radio alrededor del jugador que se da por visto. En el juego también es una distancia fija, pero su valor no se
// conoce (solo que no pasa de 2048): este es nuestro
constexpr float kSeenRadius = 1500;
uint32_t fogKey(int sx, int sy) { return uint32_t(uint16_t(sx >> 4)) << 16 | uint16_t(sy >> 4); }
}  // namespace

void GameWorld::lookAround() {
    const RefState& p = player();
    const uint32_t space = spaceOf(p);
    if (!space) return;
    auto& cells = x_.seen[space];
    const int r = int(kSeenRadius / kFogStep) + 1;
    const int px = int(std::floor(p.pos[0] / kFogStep)), py = int(std::floor(p.pos[1] / kFogStep));
    for (int y = py - r; y <= py + r; ++y)
        for (int x = px - r; x <= px + r; ++x) {
            const float dx = (float(x) + 0.5f) * kFogStep - p.pos[0], dy = (float(y) + 0.5f) * kFogStep - p.pos[1];
            if (dx * dx + dy * dy > kSeenRadius * kSeenRadius) continue;
            std::vector<uint16_t>& rows = cells[fogKey(x, y)];
            rows.resize(16);
            rows[size_t(y & 15)] |= uint16_t(1u << (x & 15));
        }
}

float GameWorld::seenAt(int cx, int cy) {
    const auto cells = x_.seen.find(spaceOf(player()));
    if (cells == x_.seen.end()) return 0;
    int n = 0;
    for (int y = cy - 1; y <= cy; ++y)
        for (int x = cx - 1; x <= cx; ++x)
            if (auto c = cells->second.find(fogKey(x, y)); c != cells->second.end() && c->second.size() == 16)
                n += (c->second[size_t(y & 15)] >> (x & 15)) & 1;
    return float(n) / 4;
}

bool GameWorld::marker(bool worldMap, float pos[3]) {
    if (!x_.markerSpace) return false;
    // Puesto en el mapa grande y ahora en una ciudad que cuelga de ese mapa (o al revés): es el mismo suelo
    const uint32_t here = player().world;
    if (!worldMap && here && here != x_.markerSpace) {
        const MapSpace mine = mapSpace(here), its = mapSpace(x_.markerSpace);
        if (mine.root == its.root) {
            std::memcpy(pos, x_.markerPos, sizeof(x_.markerPos));
            onMap(x_.markerSpace, pos);
            pos[0] = (pos[0] - mine.x) / mine.scale, pos[1] = (pos[1] - mine.y) / mine.scale;
            return true;
        }
    }
    return pointAt(x_.markerSpace, x_.markerPos, worldMap, pos);
}

void GameWorld::setMarker(bool worldMap, float x, float y) {
    x_.markerSpace = worldMap ? mapWorld() : spaceOf(player());
    x_.markerPos[0] = x, x_.markerPos[1] = y, x_.markerPos[2] = worldMap ? 0 : player().pos[2];
}

// ------------------------------------------------------------------ balizas de los amigos (help_signal.h)

uint32_t GameWorld::playerSpace(float pos[3]) {
    std::memcpy(pos, player().pos, sizeof(player().pos));
    return spaceOf(player());
}

void GameWorld::setFriends(const std::vector<Friend>& all) {
    friends_ = all;
    if (!friendTuned_ || std::any_of(all.begin(), all.end(), [&](const Friend& f) { return !f.here && friendStation(f) == friendTuned_; })) return;
    // La que se oía ya no está: se calla, y vuelve la de antes
    if (listen_ == friendTuned_) view_.radioStop(), listen_ = 0, radio_ = {};
    friendTuned_ = 0;
}

bool GameWorld::huntMark(bool worldMap, float pos[3]) {
    if (!hunt_.on()) return false;
    const RefState* s = ref(hunt_.ref);
    if (!s) s = ref(huntSite(hunt_.site).ref);  // el invitado aún no lo ha visto
    return s && pointAt(spaceOf(*s), s->pos, worldMap, pos);
}

bool GameWorld::friendAt(const Friend& f, bool worldMap, float pos[3]) {
    const Record* r = f.space ? esm_.byFormId(f.space) : nullptr;
    if (!r || (r->type != fourcc("WRLD") && r->type != fourcc("CELL"))) return false;
    if (!worldMap) return pointAt(f.space, f.pos, false, pos);
    // En el mapa grande, donde está o, puerta a puerta, por donde salió de la calle. Si por el camino hay un mundo con otro
    // mapa (Point Lookout, el Pitt), no está en este
    const uint32_t goal = mapWorld();
    uint32_t space = f.space;
    std::memcpy(pos, f.pos, sizeof(f.pos));
    for (int i = 0; space && i < 16; ++i) {
        const uint32_t root = mapSpace(space).root;
        if (root == goal) {
            onMap(space, pos);
            return true;
        }
        if (hasMap(root)) return false;
        const RefState* d = ref(doorBetween(space, goal, pos));
        const RefState* s = d && d->teleport ? ref(d->teleport) : nullptr;
        space = s ? spaceOf(*s) : 0;
        if (s) std::memcpy(pos, s->pos, sizeof(s->pos));
    }
    return false;
}

std::vector<WorldServices::FriendMark> GameWorld::friendMarks(bool worldMap) {
    std::vector<FriendMark> out;
    for (const Friend& f : friends_) {
        FriendMark m;
        m.id = f.id, m.name = f.name, m.here = f.here;
        m.onMap = friendAt(f, worldMap, m.pos);
        if (m.onMap || worldMap) out.push_back(std::move(m));
    }
    if (FriendMark m; huntMark(worldMap, m.pos)) m.name = hunt_text::kTitle, m.here = m.hunt = true, out.push_back(std::move(m));
    return out;
}

void GameWorld::radioSignal(bool found) {
    if (const Record* r = esm_.byEditorId(found ? "UIRadioSignalFound" : "UIRadioSignalLost")) view_.playSound(r->formId, nullptr);
}

// El SOS: la baliza en morse del juego, que no dice el nombre de nadie («CQ CQ CQ K», a quien escuche). Las llamadas de
// socorro con voz (VOCRadioDistressSignal01 a 03) son de Bob Andersteen y hablan de su hijo: no valen para otro
void GameWorld::friendLine(const Friend& f) {
    const Record* beep = esm_.byEditorId("UIRadioBeacon01");
    SpeechLine l;
    l.speaker = listen_;
    l.speakerName = help_text::station(f.name);
    l.text = help_text::sos(f.name);
    l.caption = true;
    const float d = view_.radio(l, beep ? beep->formId : 0);
    radio_.left = (d > 0 ? d : 8.7f) + 2.0f;  // lo que dura el pitido, y un descanso
}

std::string GameWorld::clock() {
    const double h = hour();
    char b[48];
    std::snprintf(b, sizeof b, "%02d:%02d, day %d", int(h), int((h - std::floor(h)) * 60), int(daysPassed()) + 1);
    return b;
}

void GameWorld::passHours(double hours, bool sleeping) {
    passTime(hours, sleeping);
    if (RefState& p = player(); sleeping) releaseSeat(p);
    if (sleeping ? saveOnRest : saveOnWait) autosavePending_ = true;
}

int GameWorld::itemValue(uint32_t form) {
    auto it = x_.itemValue.find(form);
    return it == x_.itemValue.end() ? -1 : it->second;
}

uint32_t GameWorld::merchantStock(uint32_t merchant) {
    const uint32_t box = merchantBox(merchant);
    return box ? box : merchant;
}

bool GameWorld::jammed(uint32_t id) { return x_.jammed.count(lockRef(id)) != 0; }

void GameWorld::lockPicked(uint32_t id) {
    const int level = lockLevel(id);
    if (!level) return;
    unlock(id);
    if (visiting_ && trade) {  // y en la partida del amigo
        f3net::Use u;
        u.what = f3net::Use::What::kUnlocked, u.ref = id;
        trade->use(u);
    }
    hooks_.actors->modMiscStat(kLocksPicked, 1);
    const std::string n = std::string("iXPRewardPickLock") + kGrades[gradeOf(level)];
    hooks_.actors->rewardXP(int(hooks_.actors->gameSetting(n, 20 + 10 * gradeOf(level))));
}

void GameWorld::lockBroken(uint32_t id) {
    id = lockRef(id);
    x_.jammed.insert(id);
    log("  " + name(id) + ": la cerradura queda inservible");
}

// TERM DNAM: dificultad (0 muy fácil ... 4 muy difícil, 5 solo con contraseña) y banderas
int GameWorld::terminalOf(uint32_t id) {
    RefState* s = ref(id);
    const Record* r = s && !x_.hacked.count(id) ? esm_.byFormId(s->base) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("TERM") || !esm_.subRecords(*r, subs, scratch)) return -1;
    int level = -1;
    for (const SubRecord& x : subs) {
        if (x.type == fourcc("DNAM") && x.size >= 2) level = x.data[1] & kTermUnlocked ? -1 : x.data[0] >= 5 ? 255 : x.data[0] * 25;
        // Su contraseña, si el jugador la ha encontrado
        if (x.type == fourcc("PNAM") && x.size >= 4 && rd32(x.data) && hooks_.actors->hasNote(rd32(x.data))) return -1;
    }
    return level;
}

void GameWorld::terminalDone(uint32_t id, bool hacked) {
    if (!hacked) {
        x_.jammed.insert(id);
        log("  " + name(id) + ": terminal bloqueado");
        return;
    }
    const int g = gradeOf(std::max(0, terminalOf(id)));
    x_.hacked.insert(id);
    log("  " + name(id) + ": terminal pirateado");
    hooks_.actors->modMiscStat(kComputersHacked, 1);
    hooks_.actors->rewardXP(int(hooks_.actors->gameSetting(std::string("iXPRewardHackComputer") + kGrades[g], 20 + 10 * g)));
}

// Un terminal cerrado: a piratearlo. true si ya se puede usar
bool GameWorld::tryTerminal(uint32_t id) {
    const int level = terminalOf(id);
    if (level < 0) return true;
    MessageBox m;
    m.kind = MessageBox::kNotification;
    m.title = level > 100 ? "Password required" : "Terminal locked";
    if (level <= 100 && !hookMenu_) {
        hookMenu_ = true;
        const bool opened = hooks_.character->open(GameMenu::kHack, int(id), [this, id] {
            hookMenu_ = false;
            RefState* s = ref(id);
            if (!s || !x_.hacked.count(id)) return;
            if (!visiting_) return void(openTerminal(id, s->base));
            f3net::Use u;  // la pantalla la pone el amigo
            u.what = f3net::Use::What::kHacked, u.ref = id;
            if (trade) askHost(u);
        });
        if (opened) return false;
        hookMenu_ = false;
    }
    openMenu(m);
    return false;
}

void GameWorld::dropItem(uint32_t form, int count, float condition) {
    if (visiting_) {  // aparece cuando lo ponga el amigo
        const float at[3] = {player().pos[0] + 50 * std::sin(player().rot[2]), player().pos[1] + 50 * std::cos(player().rot[2]), player().pos[2]};
        if (trade) trade->drop(form, count, condition, player().cell, at);
        return;
    }
    const uint32_t id = placeAtMe(kPlayer, form, 1);
    RefState* s = id ? ref(id) : nullptr;
    if (!s) return;
    s->count = count;
    x_.dropped[id] = {count, condition};
    s->pos[0] += 50 * std::sin(player().rot[2]);
    s->pos[1] += 50 * std::cos(player().rot[2]);
    view_.moveRef(id, s->pos, s->rot);
    if (trade) trade->placed(id);
}

// ------------------------------------------------------------------ salud, ventajas y efectos

void GameWorld::healthGone(uint32_t id, uint32_t cause) {
    if (id == kPlayer) {
        log("  el jugador se queda sin salud");
        hooks_.combat->playerDies();
        return;
    }
    if (!isActor(id) || hooks_.combat->isDead(id)) return;
    if (isEssential(id)) {  // cae, pero no muere
        hooks_.actors->restoreAV(id, kHealth, 1 - hooks_.actors->getAV(id, kHealth));
        return;
    }
    hooks_.combat->kill(id, cause);
}

void GameWorld::perkStage(uint32_t quest, int stage) { rt_.setStage(quest, uint16_t(stage)); }

void GameWorld::effectScript(uint32_t id, uint32_t instance, uint32_t script, int block, float seconds) {
    const float before = effectSeconds_;
    effectSeconds_ = seconds;
    rt_.runEffectScript(instance, script, uint16_t(block), id, seconds);
    effectSeconds_ = before;
}

void GameWorld::paralyzed(uint32_t id, bool on) {
    if (id != kPlayer) hooks_.combat->setRestrained(id, on);
}

bool GameWorld::conditions(const std::vector<Condition>& c, uint32_t subject, uint32_t target) {
    return evalConditions(c, subject, target, rt_);
}

// Experiencia por una muerte: según el nivel de la víctima, si la mata el jugador o uno de los suyos
void GameWorld::rewardKill(uint32_t id, uint32_t killer) {
    if (killer != kPlayer && !x_.teammates.count(killer)) return;
    const bool creature = isCreature(id);
    hooks_.actors->modMiscStat(creature ? kCreaturesKilled : kPeopleKilled, 1);
    const int level = hooks_.actors->level(id);
    const std::string kind = creature ? "iXPLevelKillCreature" : "iXPLevelKillNPC";
    int grade = 0;
    for (int g = 1; g < 5; ++g)
        if (level >= hooks_.actors->gameSetting(kind + kGrades[g], 3 * g)) grade = g;
    hooks_.actors->rewardXP(int(hooks_.actors->gameSetting(std::string("iXPRewardKillOpponent") + kGrades[grade], 10)));
}

// Marcas de radiación cerca (XRAD rads/s, XRDS radio) y subir de nivel: cada segundo
void GameWorld::runPlayer(float dt) {
    if (player().world) {
        std::memcpy(x_.outsidePos, player().pos, sizeof(x_.outsidePos));
        x_.outsideWorld = player().world;
    }
    if ((playerTimer_ += dt) < 1) return;
    const float secs = playerTimer_;
    playerTimer_ = 0;
    lookAround();
    double rads = 0;
    for (uint32_t id : hereRefs_) {
        const RefState* s = ref(id);
        if (!s || s->base != kRadiationMarker || !s->enabled) continue;
        auto it = radiation_.find(id);
        if (it == radiation_.end()) {
            std::pair<float, float> v{0, 0};
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (const Record* r = esm_.byFormId(id); r && esm_.subRecords(*r, subs, scratch))
                for (const SubRecord& x : subs) {
                    if (x.type == fourcc("XRAD") && x.size >= 4) v.first = rdf(x.data);
                    if (x.type == fourcc("XRDS") && x.size >= 4) v.second = rdf(x.data);
                }
            it = radiation_.emplace(id, v).first;
        }
        const auto& [strength, radius] = it->second;
        float d2 = 0;
        for (int i = 0; i < 3; ++i) d2 += (s->pos[i] - player().pos[i]) * (s->pos[i] - player().pos[i]);
        if (radius > 0 && d2 < radius * radius) rads += strength * (1 - std::sqrt(d2) / radius);
    }
    if (rads > 0) hooks_.actors->radiate(kPlayer, rads * secs);
    radsNow_ = rads;
    if (inCharGen_ || skipping() || conversation_ || !controls_ || hookMenu_ || menuOpen() || !hooks_.actors->levelUpPending()) return;
    for (uint32_t id : actors_)
        if (hooks_.combat->isInCombat(id) && hooks_.combat->combatTarget(id) == kPlayer) return;
    hookMenu_ = true;
    if (!hooks_.character->open(GameMenu::kLevelUp, 0, [this] { hookMenu_ = false; })) hookMenu_ = false;
}

// ------------------------------------------------------------------ retos de Conversación

// Tanto por ciento de salir bien; -1 si la frase no es un reto
int GameWorld::speechChance(const DialogInfo& in) {
    if (!(in.flags & kInfoChallenge) || in.challenge < 1) return -1;
    const int g = std::min<int>(in.challenge, 5) - 1;
    static const int kDefault[5] = {10, 40, 55, 70, 80};
    const double need = hooks_.actors->gameSetting(std::string("iSpeechChallengeDifficulty") + kGrades[g], kDefault[g]);
    const double skill = hooks_.actors->getAV(kPlayer, kSpeech) + 2 * (hooks_.actors->getAV(kPlayer, kCharisma) - 5);
    const double chance = 50 + (skill - need) * hooks_.actors->gameSetting("fSpeechChallengeMultiplier", 2) / 2;
    // A partir de cierto punto sale siempre
    if (chance >= 100 * hooks_.actors->gameSetting("fSpeechAutoSuccessThreshold", 0.9)) return 100;
    return std::max(5, int(chance));
}

// El texto de una opción lleva delante la probabilidad
std::string GameWorld::challengeTag(const DialogInfo& in) {
    const int c = speechChance(in);
    return c < 0 ? std::string() : "[Speech " + std::to_string(c) + "%] ";
}

// El jugador ha elegido un tema: si es un reto y sale mal, contesta con la frase de fracaso. true: ya está dicha
bool GameWorld::speechFails(uint32_t speaker, uint32_t id) {
    if (!id) return false;
    const int chance = speechChance(db_.infos.at(id));
    if (chance < 0 || alwaysPersuade) return false;
    const int g = std::min<int>(db_.infos.at(id).challenge, 5) - 1;
    if (int(std::uniform_int_distribution<int>(0, 99)(dice_)) < chance) {
        log("  reto de Conversación superado (" + std::to_string(chance) + " %)");
        hooks_.actors->modMiscStat(kSpeechWins, 1);
        hooks_.actors->rewardXP(int(hooks_.actors->gameSetting(std::string("iXPRewardSpeechChallenge") + kGrades[g], 5 * (g + 1))));
        return false;
    }
    log("  reto de Conversación fallado (" + std::to_string(chance) + " %)");
    x_.failedSpeech.insert(id);
    const DialogTopic* fail = nullptr;
    for (const auto& [tid, t] : db_.topics)
        if (t.edid == "SpeechChallengeFailure") fail = &t;
    return fail && say(speaker, kPlayer, fail->formId);
}

// ------------------------------------------------------------------ radio

void GameWorld::readStations() {
    if (stationsRead_) return;
    stationsRead_ = true;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm_.records()) {
        if (r.type != fourcc("REFR") || !(r.flags & 0x400) || !esm_.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("XRDO") && s.size >= 16) {
                Emitter e;
                e.ref = r.formId;
                e.range = rdf(s.data);
                e.type = int(rd32(s.data + 4));
                e.at = rd32(s.data + 12);
                emitters_.push_back(e);
            }
    }
}

// 0-1: con qué fuerza llega (0: no se oye)
float GameWorld::signalOf(const Emitter& e) {
    RefState* s = ref(e.ref);
    if (!s || !s->enabled) return 0;
    if (auto it = x_.broadcast.find(e.ref); it != x_.broadcast.end() && !it->second) return 0;
    const RefState* at = e.at ? ref(e.at) : s;
    if (!at) at = s;
    const RefState& p = player();
    switch (e.type) {
        case 1: return 1;
        case 2: return (at->world ? at->world == (p.world ? p.world : x_.outsideWorld) : sameSpace(*at, p)) ? 1.0f : 0.0f;
        case 3:
        case 4: return sameSpace(*at, p) ? 1.0f : 0.0f;
        default: break;
    }
    const uint32_t world = p.world ? p.world : x_.outsideWorld;
    if (!at->world) return sameSpace(*at, p) ? 1.0f : 0.0f;
    // Las ciudades y las calles de Washington son mundos aparte: se mide en el mapa que comparten
    if (!world || mapSpace(at->world).root != mapSpace(world).root || e.range <= 0) return 0;
    float from[3], to[3];
    std::memcpy(from, p.world ? p.pos : x_.outsidePos, sizeof from), std::memcpy(to, at->pos, sizeof to);
    onMap(world, from), onMap(at->world, to);
    const float dx = to[0] - from[0], dy = to[1] - from[1], d = std::sqrt(dx * dx + dy * dy) / e.range;
    return d >= 1 ? 0.0f : std::min(1.0f, 2 * (1 - d));
}

std::vector<WorldServices::Station> GameWorld::stations() {
    readStations();
    std::vector<Station> out;
    for (const Emitter& e : emitters_) {
        Station s;
        s.ref = e.ref;
        s.signal = signalOf(e);
        s.name = refName(e.ref);
        if (s.signal <= 0 || s.name.empty()) continue;
        // Dos emisores de la misma emisora: el que mejor llega
        auto same = std::find_if(out.begin(), out.end(), [&](const Station& o) { return o.name == s.name; });
        if (same == out.end()) out.push_back(s);
        else if (s.signal > same->signal || s.ref == x_.station) *same = s;
    }
    std::sort(out.begin(), out.end(), [](const Station& a, const Station& b) { return a.name < b.name; });
    // Las de los amigos, delante: son las que se han ido a buscar
    for (size_t i = friends_.size(); i-- > 0;) {
        if (friends_[i].here) continue;
        Station s;
        s.ref = friendStation(friends_[i]), s.name = help_text::station(friends_[i].name);
        out.insert(out.begin(), s);
    }
    return out;
}

void GameWorld::tune(uint32_t id) {
    for (const Friend& f : friends_)
        if (friendStation(f) == id) {  // sin tocar x_.station, que se guarda en la partida
            if (friendTuned_ == id) return;
            friendTuned_ = id;
            radio_ = {};
            view_.radioStop();
            log("  radio: la baliza de un amigo");
            return;
        }
    if (id == station()) return;
    friendTuned_ = 0;
    x_.station = id;
    radio_ = {};
    view_.radioStop();
    log(id ? "  radio: " + refName(id) : std::string("  radio apagada"));
}

// Empieza la conversación de una emisora por otro tema (StartRadioConversation)
void GameWorld::radioTopic(uint32_t id, uint32_t topic) {
    if (id != listen_) return;
    if (onAir().info) view_.radioStop();
    radio_ = {};
    onAir() = {};
    onAir().next = {topic ? topic : kRadioHello};
}

GameWorld::Extras::OnAir& GameWorld::onAir() {
    const RefState* s = ref(listen_);
    return x_.onAir[s ? s->base : listen_];
}

// Elige qué dice ahora: la primera frase que se puede, o una al azar de las que van juntas
bool GameWorld::radioPick(uint32_t topic) {
    const uint32_t info = infoFor(topic, listen_, kPlayer);
    if (!info) return false;
    onAir().info = info;
    onAir().response = 0;
    rt_.runRadioScript(db_.infos.at(info).beginScript, listen_, "radio");
    return onAir().info != 0;
}

// GNR cuenta en su misión las canciones de la tanda, y solo la última pone la cuenta a cero. Si la emisión empieza de nuevo con
// una tanda a medias (la antena de Three Dog, una visita, una partida de PC), ninguna canción de las primeras cumple
// sus condiciones: anuncia la música y vuelve a las noticias, para siempre. Al empezar, la tanda también empieza.
void GameWorld::radioRound() {
    const uint32_t quest = db_.infos.at(onAir().info).quest;
    rt_.setQuestVar(quest, "SongsPlayed", 0);
    rt_.setQuestVar(quest, "SongIntro", 0);
}

void GameWorld::radioLine() {
    const auto& air = onAir();
    const DialogInfo& in = db_.infos.at(air.info);
    SpeechLine l;
    l.speaker = listen_, l.info = air.info, l.response = int(air.response);
    uint32_t sound = 0;
    int number = int(air.response) + 1;
    if (air.response < in.responses.size()) {
        const Response& r = in.responses[air.response];
        l.text = textOf(r.text);
        sound = r.sound;
        if (r.number) number = r.number;
    }
    // La voz es la de quien habla (ANAM); si no lo dice, la de la emisora
    uint32_t voice = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    RefState* s = ref(listen_);
    for (uint32_t who : {in.speaker, s ? s->base : 0u})
        if (const Record* r = !voice && who ? esm_.byFormId(who) : nullptr; r && esm_.subRecords(*r, subs, scratch))
            for (const SubRecord& x : subs)
                if ((x.type == fourcc("VTCK") || x.type == fourcc("VNAM")) && x.size == 4) voice = rd32(x.data);
    voicePath(l, voice, number);
    l.speakerName = refName(listen_);
    const float d = view_.radio(l, sound);
    radio_.playing = true;
    radio_.left = (d >= 0 ? d : sound ? 60.0f : std::max(2.0f, float(l.text.size()) * 0.07f)) + 0.3f;
}

uint32_t GameWorld::radioStationOf(uint32_t base) {
    auto it = radioBase_.find(base);
    if (it != radioBase_.end()) return it->second;
    uint32_t st = 0;
    const Record* r = esm_.byFormId(base);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && r->type == fourcc("ACTI") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("RNAM") && s.size >= 4) st = rd32(s.data);
    return radioBase_[base] = st;
}

uint32_t GameWorld::drinkWaterOf(uint32_t base, uint32_t* sound) {
    auto it = drinkBase_.find(base);
    if (it == drinkBase_.end()) {
        std::pair<uint32_t, uint32_t> v{0, 0};
        const Record* r = esm_.byFormId(base);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (r && r->type == fourcc("ACTI") && esm_.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("WNAM") && s.size >= 4) v.first = rd32(s.data);
                else if (s.type == fourcc("VNAM") && s.size >= 4) v.second = rd32(s.data);
            }
        it = drinkBase_.emplace(base, v).first;
    }
    if (sound) *sound = it->second.second;
    return it->second.first;
}

bool GameWorld::drinkFrom(uint32_t id) {
    RefState* s = ref(id);
    uint32_t sound = 0;
    const uint32_t water = s ? drinkWaterOf(s->base, &sound) : 0;
    if (!water) return false;
    const WaterKind& wk = waterKind(esm_, water);
    if (wk.drinkSpell) hooks_.actors->castOnSelf(kPlayer, wk.drinkSpell);
    if (sound) view_.playSound(sound, s->pos);
    log("  bebe de " + name(id) + " (" + name(water) + ")");
    return true;
}

uint32_t GameWorld::stationRef(uint32_t station) {
    readStations();
    uint32_t best = 0;
    float signal = 0;
    for (const Emitter& e : emitters_) {
        const RefState* s = ref(e.ref);
        if (e.ref != station && (!s || s->base != station)) continue;
        const float g = signalOf(e);
        if (g > signal) signal = g, best = e.ref;
    }
    return best;
}

uint32_t GameWorld::worldRadio(uint32_t& from) {
    constexpr float kHear = 1200;  // ~17 m
    from = 0;
    const RefState& p = player();
    float bestD = kHear * kHear;
    uint32_t station = 0;
    auto consider = [&](uint32_t id, uint32_t st) {
        const RefState* s = ref(id);
        if (!s || !s->enabled || !st || !sameSpace(*s, p)) return;
        const float dx = s->pos[0] - p.pos[0], dy = s->pos[1] - p.pos[1], dz = s->pos[2] - p.pos[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < bestD) bestD = d, station = st, from = id;
    };
    for (uint32_t id : hereRefs_)
        if (const RefState* s = ref(id); s && s->open && s->baseType == fourcc("ACTI")) consider(id, radioStationOf(s->base));
    for (const auto& [id, st] : npcRadio_) consider(id, st);
    if (!station) return 0;
    const uint32_t r = stationRef(station);
    if (!r) from = 0;
    return r;
}

void GameWorld::movers(std::vector<Mover>& out) {
    out.clear();
    for (const auto& [id, w] : walkers_) {
        if (w.speed <= 0) continue;
        const RefState* s = ref(id);
        if (!s || !s->enabled || !here(*s)) continue;
        const Record* b = esm_.byFormId(s->base);
        if (!b || b->type != fourcc("NPC_") || isDead(id)) continue;
        Mover m{id, {s->pos[0], s->pos[1], s->pos[2]}, w.speed};
        out.push_back(m);
    }
}

bool GameWorld::radioSpeaker(float pos[3]) {
    const RefState* s = radioFrom_ ? ref(radioFrom_) : nullptr;
    if (!s) return false;
    std::memcpy(pos, s->pos, sizeof(s->pos));
    pos[2] += s->actor ? 60.0f : 10.0f;
    return true;
}

void GameWorld::runRadio(float dt) {
    // La del Pip-Boy; si está apagado, la de la radio del mundo encendida más cercana
    uint32_t from = 0;
    const uint32_t want = station() ? station() : outsideRadio ? 0 : worldRadio(from);
    if (want != listen_) {
        if (listen_) view_.radioStop();
        listen_ = want;
        radio_ = {};
    }
    radioFrom_ = from;
    if (!listen_) return;
    if (friendTuned_) {
        if ((radio_.left -= dt) > 0 || view_.radioBusy()) return;
        for (const Friend& f : friends_)
            if (friendStation(f) == friendTuned_) return friendLine(f);
        return;
    }
    if ((radio_.check += dt) > 2) {  // sin señal: se calla, y vuelve cuando llega
        radio_.check = 0;
        readStations();
        float signal = 0;
        for (const Emitter& e : emitters_)
            if (e.ref == listen_) signal = signalOf(e);
        if (signal <= 0 && !radio_.lost) view_.radioStop(), radio_.playing = false, radio_.left = 0;
        radio_.lost = signal <= 0;
    }
    if (radio_.lost) return;
    if ((radio_.left -= dt) > 0 || view_.radioBusy()) return;
    const uint32_t station = listen_;
    auto& air = onAir();
    if (air.info && !db_.infos.count(air.info)) air = {};  // de un DLC que ya no está
    if (air.info) {
        const DialogInfo& in = db_.infos.at(air.info);
        if (!radio_.playing || ++air.response < in.responses.size()) {  // sigue por donde iba, o la frase de después
            radioLine();
            return;
        }
        air.info = 0;
        markSaid(in, station);
        air.next = (in.flags & 0x01) ? std::vector<uint32_t>{} : in.choices;
        rt_.runRadioScript(in.endScript, station, "radio (al acabar)");
        if (station != listen_) return;
    }
    if (air.next.empty()) air.next = {kRadioHello};
    // Con varios temas detrás, el original elige uno a suertes y, si no tiene nada que decir, otro de los que quedan. En orden, GNR
    // nunca ponía las 8 piezas instrumentales ni contaba lo que ha hecho el jugador
    std::vector<uint32_t> next = air.next;
    std::shuffle(next.begin(), next.end(), dice_);
    air.next.clear();
    for (uint32_t t : next)
        if (radioPick(t)) {
            if (t == kRadioHello) radioRound();
            radioLine();
            return;
        }
    radio_.left = next.front() == kRadioHello ? 5.0f : 0.0f;  // nada que decir: otra vez desde el principio
}

}  // namespace f3
