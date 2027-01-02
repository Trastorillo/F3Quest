#include "world/hunt.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "net/scene.h"
#include "world/game_world.h"
#include "world/whale.h"

namespace f3 {
namespace {
constexpr float kFar = 15000;      // 214 m: más lejos que las celdas montadas. Nada aparece ni se va a la vista
constexpr float kCalm = 3;         // s seguidos sin nada delante antes del aviso
constexpr uint32_t kCapsForm = 0xF;
}  // namespace

const HuntSite& huntSite(int i) {
    static const HuntSite k[kHuntSites] = {
        {0x28FEC, "Evergreen Mills", false, false, {{-70933, -25303, 13386}, {-70537, -25239, 13406}, {-71063, -25573, 13384}}},
        {0x6D950, "Takoma Park", false, true, {{85530, -6518, 12348}, {85111, -7039, 12371}, {85974, -8079, 12375}}},
        {0x97F2D, "Jury Street Metro Station", false, true, {{-44203, -11019, 14411}, {-43276, -10891, 14347}, {-42986, -10689, 14346}}},
        {0x1F1F9, "the Galaxy News Radio plaza", true, true, {{56916, -25605, 11693}, {57214, -25615, 11682}, {57211, -25120, 11639}}},
        {0x9DC4F, "the Capitol Building", false, true, {{8745, 1413, 7264}, {8343, 933, 7264}, {8472, 1200, 7273}}},
    };
    return k[std::clamp(i, 0, kHuntSites - 1)];
}

int HuntClock::weekendOf(const std::tm& day) {
    // Días desde el 1-1-1970, que fue jueves
    const int y = day.tm_year + 1900 - (day.tm_mon < 2), m = (day.tm_mon + 10) % 12;  // marzo, 0
    const int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day.tm_mday - 1 - 719468;
    const int friday = days - 1;
    return friday >= 0 && friday % 7 <= 2 ? friday / 7 + 1 : 0;
}

int HuntClock::weekend(std::time_t now) const {
    if (mode == Off) return 0;
    if (mode == On) return 1000000 + turn;
    std::tm day{};
#ifdef _WIN32
    localtime_s(&day, &now);
#else
    localtime_r(&now, &day);
#endif
    return weekendOf(day);
}

std::string hunt_text::sighted(const std::string& where) {
    return "A Super Mutant Behemoth has been sighted near " + where + ". It is marked on your map, and it will not wait past Sunday.\n\n"
           "Vault-Tec reminds you that there is safety in numbers. Bring friends who run slower than you.";
}

// ---------------------------------------------------------------- en la partida

// A qué distancia está el jugador de ese sitio; en otro mundo o celda, muy lejos
float GameWorld::awayFrom(const RefState& s, const float pos[3]) {
    const RefState& me = player();
    if (s.world ? s.world != me.world : s.cell != me.cell) return 1e9f;
    return std::hypot(me.pos[0] - pos[0], me.pos[1] - pos[1]);
}

// Uno nuevo en el mismo mundo o celda que at. Solo lejos del jugador
uint32_t GameWorld::huntPlace(uint32_t at, uint32_t base, const float pos[3], float yaw) {
    const uint32_t id = placeAtMe(at, base, 1);
    RefState *s = id ? ref(id) : nullptr, *a = ref(at);
    if (!s || !a) return 0;
    const uint32_t cell = a->world ? cellAt(a->world, pos[0], pos[1]) : a->homeCell;
    if (cell) setCell(*s, cell);
    std::memcpy(s->pos, pos, sizeof(s->pos));
    s->rot[0] = s->rot[1] = 0, s->rot[2] = yaw;
    s->homeCell = s->cell;
    std::memcpy(s->homePos, s->pos, sizeof(s->pos)), std::memcpy(s->homeRot, s->rot, sizeof(s->rot));
    return id;
}

bool GameWorld::beginHunt() {
    for (int i = 0; i < kHuntSites; ++i) {
        const int n = (huntWeekend + i) % kHuntSites;
        const HuntSite& site = huntSite(n);
        RefState* s = ref(site.ref);
        if (!s || !s->actor) continue;
        const bool dead = isDead(site.ref);
        if (!dead && (site.quest || !s->enabled)) continue;  // lo lleva una misión, o aún no ha salido
        uint32_t who = site.ref;
        if (dead) {
            const Record* base = esm_.byEditorId("CrSuperMutantBehemoth");
            if (awayFrom(*s, s->homePos) < kFar) continue;
            who = base ? huntPlace(site.ref, base->formId, s->homePos, s->homeRot[2]) : 0;
            if (!who) continue;
        }
        hunt_ = {huntWeekend, n, who, dead, false, {}};
        log(std::string("cacería: un behemoth en ") + site.name + (dead ? ", nuevo" : ", el de siempre"));
        tellHunt();
        return true;
    }
    return false;
}

// A los invitados que ya están
void GameWorld::tellHunt() {
    if (!trade || visiting_) return;
    f3net::SceneNews n;
    n.what = f3net::SceneNews::What::kHunt, n.ref = hunt_.ref, n.value = uint32_t(hunt_.site + 1), n.place = kWasteland;
    trade->whale(n);
}

void GameWorld::huntNews(const f3net::SceneNews& n) {
    const bool was = hunt_.on();
    const uint32_t old = hunt_.ref;
    hunt_ = {};
    hunt_.site = int(n.value) - 1, hunt_.ref = n.ref;
    if (was && !hunt_.on()) notify(n.ref && n.ref == old ? hunt_text::kDone : hunt_text::kOver);
}

void GameWorld::endHunt(bool killed) {
    const uint32_t ref = hunt_.ref;
    if (!killed && hunt_.fresh) {
        setEnabled(ref, false);
        for (uint32_t id : hunt_.mates) if (!isDead(id)) setEnabled(id, false);
    }
    const int weekend = hunt_.weekend;
    hunt_ = {};
    hunt_.weekend = weekend;  // ya no hay otra hasta el que viene
    hunt_.ref = killed ? ref : 0;
    tellHunt();
    hunt_.ref = 0;
    log(killed ? "cacería: cazado" : "cacería: se acabó");
    if (killed) hooks_.actors->addItem(ref, kCapsForm, Hunt::kCaps * (1 + guestsHere()), true);
    notify(killed ? hunt_text::kDone : hunt_text::kOver);
}

int GameWorld::guestsHere() const { return int(std::count_if(friends_.begin(), friends_.end(), [](const Friend& f) { return f.here; })); }

void GameWorld::runHunt(float dt) {
    if (hunt_.on() && !hunt_.told) {
        const bool calm = !menuOpen() && !hookMenu_ && !conversation_ && player().world && !hooks_.combat->isInCombat(QuestRuntime::kPlayerRef);
        huntCalm_ = calm ? huntCalm_ + dt : 0;
        const std::string text = hunt_text::sighted(huntSite(hunt_.site).name);
        if (huntCalm_ > kCalm && ask(text, {"OK"}, [](int) {}, hunt_text::kTitle)) hunt_.told = true, huntCalm_ = 0;
    }
    if (visiting_ || (huntWait_ += dt) < 1) return;
    huntWait_ = 0;
    if (!hunt_.on()) {
        if (huntWeekend && huntWeekend != hunt_.weekend && player().world && mapSpace(player().world).root == kWasteland && !inCharGen_) beginHunt();
        return;
    }
    RefState* s = ref(hunt_.ref);
    if (!s) return endHunt(false);
    if (hunt_.fresh) s->script = 0;  // el suyo cuenta los cinco del juego, para su logro
    if (isDead(hunt_.ref)) return endHunt(true);
    const float far = awayFrom(*s, s->pos);
    if (!s->enabled || (huntWeekend != hunt_.weekend && far > kFar)) return endHunt(false);
    // Uno más por cada invitado, mientras no hayan llegado
    const HuntSite& site = huntSite(hunt_.site);
    const Record* mate = esm_.byEditorId("EncSuperMutantGunOrMelee");
    if (!mate || far < kFar || (!hunt_.fresh && !site.company)) return;
    for (int i = int(hunt_.mates.size()); i < std::min(guestsHere(), 3); ++i)
        if (const uint32_t id = huntPlace(site.ref, mate->formId, site.mates[i], 0)) hunt_.mates.push_back(id);
        else break;
}

}  // namespace f3
