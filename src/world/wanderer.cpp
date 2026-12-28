#include "world/wanderer.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "data/own_records.h"
#include "world/game_world.h"
#include "world/origami.h"
#include "world/quest.h"

namespace f3 {
namespace {

constexpr int kEach = 3;  // figuras por kit

// Lo que dice al pasar, al jugador o a quien tenga al lado
const char* const kPreachLines[] = {
    "I made all this, you know. Carried the whole wasteland here by myself. You're welcome.",
    "This is version {version} of the world. The last one had more holes in the floor.",
    "Have you seen an origami fox? Paper, about this big. It's mine.",
    "I am the creator of this world, friend. Got any spare caps?",
    "I folded them all myself. Every crease. And the wind took them away...",
    "If something looks broken, don't worry. I'm fixing it in the next version.",
    "I ported all of this! Ported! Why does nobody here know what that means?",
    "A creator runs on coffee. And there isn't a decent cup left in this town.",
    "I had an ocean once. A whole ocean, and a boy in green to sail it. Here I get a puddle with a bomb in it.",
    "Beep, beep! Out of the way! Can't you hear the karts? They're on the last lap!",
    "The plumber said he'd come and wash all this off. Any day now.",
};

// Lo que le contesta cualquiera
const char* const kReplies[] = {
    "Sure you did, TrAsToRiLlo. Sure you did.",
    "Oh, for crying out loud. Not again.",
    "You made the world? Then you've got a lot to answer for.",
    "Somebody get this man some clean water.",
    "Goggles, versions, paper birds... You've been out in the sun too long.",
    "Uh-huh. And I'm the President of the United States.",
    "Keep walking, crazy.",
    "Plumbers, karts, talking boats... What have you been drinking?",
};
// Los que tienen algo suyo que decir. what: a él; about: al jugador que pregunta
struct Neighbour { uint32_t base; const char* what; const char* about; };
const Neighbour kNeighbours[] = {
    {0x00000A60, "That's enough, TrAsToRiLlo. You're scaring folks. Go get some sleep.",
     "TrAsToRiLlo? Crazy as a loon, but harmless. Says he ported the whole world. I asked him ported it from where, and he cried a little."},
    {0x00000A6F, "Blasphemy! This world is the work of Atom, and Atom alone!",
     "A lost soul. He claims Atom's holy work as his own. I pray for him. Loudly, so that he can hear me."},
    {0x00000A70, "Atom made this world, poor thing. Not you.", "He told me he put the puddle there himself. The puddle! We pray for him every morning."},
    {0x0002D3C0, "Ooh! What was version one like? Did it have more legs?",
     "Oh, I love him! He's completely out of his mind. He says there are little paper animals all over the wasteland, and you know what? There are!"},
    {0x00000A65, "Come on, buddy. Let's get some food in you.",
     "TrAsToRiLlo? Nuttier than a squirrel. He folds paper animals and talks to people who aren't there. 'Users', he calls them."},
    {0x00000A71, "One more word about your version numbers and I'll give you a new face.",
     "The nut? Told me I walk through tables because he hasn't fixed me yet. I nearly fixed him."},
    {0x00000A62, "If you made the world, pal, we need to talk about my skin.",
     "He's nuts, but he's nice to me. Said he was sorry about the face. Said it wasn't his texture. Whatever that means."},
    {0x00000A63, "Honey, if you made all this, you owe me a better room.", "Harmless. He pays in paper birds and thinks coffee is holy. I've had worse in here."},
    {0x00000A61, "The creator, is it? Then create yourself some caps and pay your tab.",
     "Mad as a bag of radroaches. Says he made my saloon. I told him he could make it a drink he's paid for."},
    {0x00000A6E, "You again? Take two of these and stop telling people you made them.",
     "Delusions of grandeur. Keeps asking me for coffee. Medically speaking, he's bananas."},
    {0x00000A6B, "Then make me a new water filter, creator.", "He's lost it. Comes by, looks at our counter and says 'still at the right height'. Then he writes it down."},
    {0x00000A64, "If you made the pipes, you made them badly!", "Says the leaks are on his list. Everything's on his list. Crazy old coot."},
};

// Una pista por figura (origami_spots.inc). Da la siguiente de las que faltan, así que van por zonas, de lo más cercano a lo más lejano
struct Clue { const char* figure; const char* says; };
const Clue kClues[] = {
    {"bulldog", "The bulldog went where the noodles are, right here in Megaton. Follow the smell of an old brass lantern."},
    {"fox", "The fox likes bad company. He's in the saloon up the ramp, where the drinks are watered and the owner counts every cap."},
    {"cuckoo_clock", "You won't find the cuckoo clock on a table. Look up, at a wall in Moriarty's. It's right twice a day. I checked."},
    {"owl", "The owl moved in with a woman who writes books. If she asks you to help with the research, run."},
    {"mouse", "The mouse went where nobody asks you for rent. In Megaton, the ones with no house of their own all share one. Check the dinner table."},
    {"buddha", "The Buddha is sitting very still among people who pray to a bomb. He doesn't mind. He doesn't mind anything."},
    {"sparrow", "The sparrow is nesting in an empty house in Megaton. The sheriff has been known to give it to whoever takes care of that bomb."},
    {"hereford", "The Hereford is a cow with one head. People here find that disturbing. She's up on a broken bridge, in Arefu, in the house of a family that's very, very quiet."},
    {"cow_skull", "The cow skull is in Arefu too, at Evan King's. He guards that whole bridge, and he hasn't noticed it's paper."},
    {"unicorn", "The unicorn joined a club. It's in a big town that isn't big at all, full of kids who got too old for a cave."},
    {"violinist", "The violinist found the last real music in the wasteland. An old lady lives there alone, with a radio and no strings to play on. Be polite."},
    {"cuckoo", "The cuckoo is in Girdershade, with the biggest Nuka-Cola fan alive. It's the one thing in that house that isn't a bottle."},
    {"rabbit", "The rabbit went down a hole, of course. It's in a cave where nobody is over sixteen, in the shop where they used to sell souvenirs."},
    {"fox_wedding", "The foxes got married at sea, on a ship that never sails. I wasn't invited, and I folded the groom! Try the upper deck."},
    {"fox_bride", "The fox bride slipped away from her own party. She's still on that upper deck in Rivet City, and she isn't alone."},
    {"fox_groom", "The fox groom? Find the bride. He hasn't left her side since the wedding. Rivet City, upper deck."},
    {"whale", "This whale is a small one, don't get excited. She picked the only ship that swims worse than she does. Rivet City, upper deck, on a low table."},
    {"ship", "I folded a ship and she sailed into a bigger ship. Rivet City, upper deck. Somebody has set the table around her."},
    {"seahorse", "The seahorse drinks. It's in the belly of Rivet City, in a bar with a muddy name. Count the empty bottles."},
    {"butterflyfish", "The butterflyfish swam up instead of down. It's in the bridge tower of Rivet City, watching a game of chess nobody finishes."},
    {"harpy", "The harpy went down to Underworld, and she kept going, to the ninth circle. They serve drinks there."},
    {"grim_reaper", "The Grim Reaper took a room in a city where everybody already looks dead. He says business is slow. Ask Carol, in Underworld."},
    {"violin", "The violin has expensive taste. It's in a suite in the tallest tower in the wasteland, the one with the doorman who hates everybody."},
    {"dragon", "The dragon sleeps at the very top of Tenpenny Tower, in the penthouse. Dragons always end up with the rich."},
    {"griffin", "The griffin signed up with the Brotherhood. It's inside the Citadel, on a desk in the B Ring. They won't let just anybody walk in."},
    {"red_panda", "The red panda never saw the sun. I left it by the projector, in the classroom of the vault you grew up in. If you missed it, that room is shut for good. I won't hold it against you."},
};
static_assert(kClueFirst + std::size(kClues) <= kReplyFirst);

}  // namespace

int wandererClues() { return int(std::size(kClues)); }
const char* wandererClueFigure(int i) { return kClues[i].figure; }

std::string& programVersion() {
    static std::string v = "?";
    return v;
}

void addWandererDialogue(QuestDb& db, uint32_t greeting) {
    Quest q;
    q.formId = kWandererQuest, q.edid = "F3QWanderer", q.flags = 0x01 | 0x04, q.priority = 200;
    db.quests[q.formId] = q;
    auto topic = [&](uint32_t id, const char* edid, const char* name, uint8_t type, uint8_t flags) {
        DialogTopic t;
        t.formId = id, t.edid = edid, t.name = name, t.type = type, t.flags = flags, t.priority = 50;
        t.quests.push_back(kWandererQuest);
        db.topics[id] = t;
    };
    topic(kWandererFigures, "F3QWandererFigures", "About your origami figures...", kTopicTopic, 0x02);
    topic(kWandererClue, "F3QWandererClue", "Can you give me a clue?", kTopicTopic, 0x02);
    topic(kWandererWorld, "F3QWandererWorld", "Did you really create the world?", kTopicTopic, 0x02);
    topic(kWandererCoffee, "F3QWandererCoffee", "Can I buy you a coffee?", kTopicTopic, 0x02);
    topic(kWandererOpen, "F3QWandererOpen", "Sure. Open your page in the web browser.", kTopicTopic, 0);
    topic(kWandererLater, "F3QWandererLater", "Maybe later.", kTopicTopic, 0);
    topic(kWandererPorts, "F3QWandererPorts", "Have you made any other worlds?", kTopicTopic, 0x02);
    topic(kWandererPortsOpen, "F3QWandererPortsOpen", "Show me. Open your GitHub in the web browser.", kTopicTopic, 0);
    topic(kWandererPortsLater, "F3QWandererPortsLater", "I think you need to lie down.", kTopicTopic, 0);
    topic(kWandererPreach, "F3QWandererPreach", "", kTopicMisc, 0);
    auto line = [&](uint32_t id, uint32_t of, uint16_t flags, std::vector<std::string> says) -> DialogInfo& {
        DialogInfo in;
        in.formId = id, in.topic = of, in.quest = kWandererQuest, in.flags = flags;
        for (size_t i = 0; i < says.size(); ++i) {
            Response r;
            r.number = uint8_t(i + 1), r.text = says[i];
            in.responses.push_back(r);
        }
        db.infosByQuest[kWandererQuest].push_back(id);
        if (auto t = db.topics.find(of); t != db.topics.end()) {
            t->second.infos.push_back(id);
            if (std::find(t->second.quests.begin(), t->second.quests.end(), kWandererQuest) == t->second.quests.end())
                t->second.quests.push_back(kWandererQuest);
        }
        return db.infos[id] = in;
    };
    line(kMeet, greeting, kInfoSayOnce,
         {"You there! Yes, you, with the goggles. You can see me, can't you? My name is TrAsToRiLlo, and I am the creator of this world.",
          "I brought it all here, piece by piece. The sky, the dust, this town. It's on version {version} now. Everybody in Megaton thinks I'm crazy.",
          "But I've lost my origami figures. I folded every one of them, and the wind scattered them all over the wasteland. {all} of them!",
          "Will you look for them? They like tables and counters. Read the note on each one, then come and tell me.",
          "I'll give you a Power Armor Repair Kit for every three you find. Creator's honor."});
    line(kHasKits, greeting, 0, {"I can see it in your eyes. You've found some of my figures, haven't you? Tell me everything."});
    line(kHello1, greeting, kInfoRandom, {"Ah, you again. Welcome to version {version} of the world."});
    line(kHello2, greeting, kInfoRandom, {"Mind the dust, I put it there myself. Any news of my figures?"});
    line(kHello3, greeting, kInfoRandom | kInfoRandomEnd, {"The creator is listening. But be quick, there's a sunset I have to finish."});
    line(kGiveKits, kWandererFigures, 0,
         {"{found} of {all}! I thought I'd never hear of them again. Leave them where they are, they look happy there.",
          "And a deal's a deal. Here: {kits}. Good for a whole suit of power armor, like new."});
    line(kAllDone, kWandererFigures, 0,
         {"All {all} of them. You found every single one. I made the whole world, and that's still the nicest thing anyone's done for me in it."});
    line(kNoneYet, kWandererFigures, 0,
         {"Nothing yet? Start here in Megaton. The saloon, the store, the Brass Lantern... I think I left one in each.",
          "Get close, read the note, and keep count. Three figures, one Power Armor Repair Kit."});
    line(kSomeFound, kWandererFigures, 0, {"That's {found} of {all}. {next}"});
    for (uint32_t i = 0; i < std::size(kClues); ++i) line(kClueFirst + i, kWandererClue, 0, {kClues[i].says});
    line(kWorldLine, kWandererWorld, 0,
         {"Well... other people dreamed it first, a long time ago. But I'm the one who ported it. Rock by rock, so you could stand in it.",
          "It's on version {version} now. If you fall through the floor, that's not a bug. That's an unfinished basement."});
    DialogInfo& ask = line(kCoffeeAsk, kWandererCoffee, 0,
         {"You'd do that? Making worlds is thirsty work, and all I've had today is irradiated water.",
          "I have a page out there, beyond the wasteland: ko-fi.com/trastorillo. Shall I open it for you?"});
    ask.choices = {kWandererOpen, kWandererLater};
    line(kCoffeeOpen, kWandererOpen, 0, {"Bless you, friend. I'll put your name on a cloud."});
    line(kCoffeeLater, kWandererLater, 0, {"No hurry. The world isn't going anywhere. I'd know."});
    // Sus otros ports: WakerQuest, Mareshine Quest (Super Mario Sunshine) y QuestGP (Mario Kart Arcade GP). Todo verdad, y no hay quien se lo crea
    DialogInfo& ports = line(kPortsAsk, kWandererPorts, 0,
         {"Others? Ha! In WakerQuest I flooded a whole kingdom and gave a boy in green a boat that talks. The boat had opinions. Mostly about the wind.",
          "Then there's Mareshine. An island, all sunshine, and a plumber washing the walls with a water pump on his back. The pump talks too. No, I don't know why they all talk to me.",
          "And QuestGP! That same plumber, a gorilla and a princess, in tiny karts, throwing turtle shells at each other. I told Doctor Church. He took my temperature twice.",
          "You don't believe me either. But I keep my worlds in a place called GitHub: github.com/Trastorillo. Shall I open the door?"});
    ports.choices = {kWandererPortsOpen, kWandererPortsLater};
    line(kPortsOpen, kWandererPortsOpen, 0, {"Go on, look! And if you meet a plumber, tell him he still owes me a coffee."});
    line(kPortsLater, kWandererPortsLater, 0, {"That's what the talking boat said."});
    // La ballena. Las cifras, de una en una
    topic(kWandererWhale, "F3QWandererWhale", "About the paper whale...", kTopicTopic, 0x02);
    std::vector<uint32_t> mine, theirs;
    for (uint32_t i = 0; i <= 10; ++i) {
        topic(kWhaleMine + i, ("F3QWhaleMine" + std::to_string(i)).c_str(), i < 10 ? std::to_string(i).c_str() : "I didn't see it.", kTopicTopic, 0);
        topic(kWhaleTheirs + i, ("F3QWhaleTheirs" + std::to_string(i)).c_str(), i < 10 ? std::to_string(i).c_str() : "My friend didn't see it.", kTopicTopic, 0);
        mine.push_back(kWhaleMine + i), theirs.push_back(kWhaleTheirs + i);
    }
    line(kWhaleTale, kWandererWhale, 0,
         {"I folded one too big for any table. So I let her go.",
          "Nobody has ever seen her sober. And nobody has ever seen her alone. So bring a friend, share a bottle, and look up at the open sky."});
    line(kWhaleAsk, kWandererWhale, 0,
         {"She came! You both saw her, didn't you? She's carrying the way to my museum. I painted it on her myself.",
          "One number is a riddle. Two numbers are a place. What did she show you?"}).choices = mine;
    line(kWhaleDone, kWandererWhale, 0,
         {"She won't come back. She's done what I folded her for. Go west, past Shalebridge. Look for the train that never came down."});
    line(kWhaleRiddleMine, kWhaleMine + 10, 0, {"Too much to drink? All right, creator's privilege. {riddle}", "So, what was it?"}).choices = mine;
    line(kWhaleRiddleTheirs, kWhaleTheirs + 10, 0, {"Two of you, and nobody looks up. {riddle2}", "So, what was it?"}).choices = theirs;
    for (uint32_t i = 0; i < 10; ++i) {
        const std::string n = std::to_string(i);
        line(kWhaleHeard + i, kWhaleMine + i, 0, {"A " + n + ". Black paint, my best brush. And your friend? What did she show them?"}).choices = theirs;
        line(kWhaleYes + i, kWhaleTheirs + i, 0,
             {"Yes. Yes! That's it, that's exactly what I painted. Give me your map.",
              "There. West, past Shalebridge, under a train that never came down. Everything I ever folded is waiting for you."});
        line(kWhaleWrong + i, kWhaleTheirs + i, 0, {"No, no. That's not what I painted. Talk to each other, and come back when you agree."});
    }
    topic(kWandererReply, "F3QWandererReply", "", kTopicMisc, 0);
    topic(kWandererWho, "F3QWandererWho", "Who's the man who says he made the world?", kTopicTopic, 0x02);
    for (uint32_t i = 0; i < std::size(kNeighbours); ++i) {
        line(kRetortFirst + i, kWandererReply, 0, {kNeighbours[i].what});
        line(kOpinionFirst + i, kWandererWho, 0, {kNeighbours[i].about});
    }
    for (uint32_t i = 0; i < std::size(kReplies); ++i) line(kReplyFirst + i, kWandererReply, kInfoRandom | (i + 1 == std::size(kReplies) ? kInfoRandomEnd : 0), {kReplies[i]});
    const uint32_t n = uint32_t(std::size(kPreachLines));
    for (uint32_t i = 0; i < n; ++i) line(kPreachFirst + i, kWandererPreach, kInfoRandom | (i + 1 == n ? kInfoRandomEnd : 0), {kPreachLines[i]});
}

std::string wandererText(const std::string& in, const WandererState& s) {
    const int left = kEach - s.found % kEach;
    const std::string next = s.found + left > s.all ? "Just the last ones left. No more kits, but it would mean the world to me."
                                                    : std::to_string(left) + " more and I'll have a repair kit for you.";
    const std::pair<const char*, std::string> words[] = {
        {"{version}", s.version}, {"{found}", std::to_string(s.found)}, {"{all}", std::to_string(s.all)}, {"{next}", next}, {"{riddle}", whaleRiddle(s.mine)}, {"{riddle2}", whaleRiddle(s.theirs)},
        {"{kits}", s.kits == 1 ? "one Power Armor Repair Kit" : std::to_string(s.kits) + " Power Armor Repair Kits"}};
    std::string out = in;
    for (const auto& [what, by] : words)
        for (size_t at; (at = out.find(what)) != std::string::npos;) out.replace(at, std::string(what).size(), by);
    return out;
}

// ---------------------------------------------------------------- en el mundo

// La siguiente de las que faltan, detrás de la última que ha dicho; -1 si están todas
int GameWorld::nextClue() const {
    const int n = wandererClues();
    for (int i = 0; i < n; ++i)
        if (const int at = (clueAt_ + i) % n; !origamiFound_.count(wandererClueFigure(at))) return at;
    return -1;
}

int GameWorld::kitsOwed() const { return int(origamiFound_.size()) / kEach - kitsGiven_; }

WandererState GameWorld::wandererState() const {
    return {programVersion(), int(origamiFound_.size()), int(origamiSpots().size()), kitsOwed(), whaleSecret_.mine, whaleSecret_.theirs};
}

// En Megaton: la primera vez aparece junto a la bomba, y desde entonces es uno más de la partida
void GameWorld::placeWanderer() {
    if (visiting_ || restoring_ || refs_.count(kWandererRef) || !esm_.byFormId(kWandererBase)) return;
    const uint32_t world = worldOfCell(player().cell);
    const Record* w = world ? esm_.byFormId(world) : nullptr;
    if (!w || esm_.editorId(*w) != "MegatonWorld") return;
    const RefState* bomb = ref(kMegatonBomb);
    if (!bomb || !bomb->cell) return;
    NavPoint at;
    if (!nav().randomNear(navCells(bomb->world, bomb->cell, bomb->pos), bomb->pos, 700, 7, at)) return;
    RefState s;
    s.ref = kWandererRef, s.base = kWandererBase, s.placed = true;
    setCell(s, bomb->cell);
    for (size_t i = 0; i < 3; ++i) s.pos[i] = at[i];
    fillBase(s);
    const RefState& r = refs_.emplace(s.ref, std::move(s)).first->second;
    if (!here(r)) return;
    addHere(r.ref);
    log("  aparece TrAsToRiLlo");
    view_.placed(r.ref, r.base, r.pos, r.rot);
}

// Sus frases dependen de cómo vaya la búsqueda; y solo dice las suyas
bool GameWorld::wandererSays(uint32_t info, uint32_t speaker) {
    if (!isWandererLine(info) || (speaker == kWandererRef) != (info < kReplyFirst || isWhaleLine(info))) return false;
    if (isWhaleLine(info)) {
        const WhaleSecret& k = whaleSecret_;
        if (info >= kWhaleYes) return whaleGuess_ == k.mine && int(info - kWhaleYes) == k.theirs;
        if (info >= kWhaleWrong) return whaleGuess_ != k.mine || int(info - kWhaleWrong) != k.theirs;
        return info == kWhaleTale ? k.stage == WhaleSecret::kNone : info == kWhaleAsk ? k.stage == WhaleSecret::kSeen : info == kWhaleDone ? k.stage == WhaleSecret::kFound : true;
    }
    if (info >= kReplyFirst) {  // los vecinos
        if (info < kRetortFirst) return true;
        if (info >= kOpinionFirst && !said_.count(kMeet)) return false;
        return baseOf(speaker) == kNeighbours[info - (info >= kOpinionFirst ? kOpinionFirst : kRetortFirst)].base;
    }
    if (info >= kClueFirst && info < kClueFirst + std::size(kClues)) return int(info - kClueFirst) == nextClue();
    const int found = int(origamiFound_.size()), all = int(origamiSpots().size()), kits = kitsOwed();
    switch (info) {
        case kHasKits: case kGiveKits: return kits > 0;
        case kAllDone: return kits <= 0 && found >= all;
        case kNoneYet: return kits <= 0 && !found;
        case kSomeFound: return kits <= 0 && found && found < all;
        default: return true;
    }
}

void GameWorld::wandererSaid(uint32_t info) {
    if (info >= kClueFirst && info < kClueFirst + std::size(kClues)) clueAt_ = int(info - kClueFirst) + 1;  // la próxima vez, otra
    if (info >= kWhaleHeard && info < kWhaleHeard + 10) whaleGuess_ = int(info - kWhaleHeard);
    if (info >= kWhaleYes && info < kWhaleYes + 10 && whaleSecret_.stage == WhaleSecret::kSeen) {
        whaleSecret_.stage = WhaleSecret::kFound;
        x_.markerSpace = kWasteland;
        std::memcpy(x_.markerPos, kMuseumAt, sizeof(x_.markerPos));
        openMuseum();
        notify("The place is marked on your map.");
    }
    if (info == kGiveKits && kitsOwed() > 0) {
        const int n = kitsOwed();
        kitsGiven_ += n;
        hooks_.actors->addItem(QuestRuntime::kPlayerRef, kRepairKit, n, false);
    } else if (info == kCoffeeOpen) {
        view_.openCoffeePage();
    } else if (info == kPortsOpen) {
        view_.openPortsPage();
    }
}

// Le contesta aquel a quien se lo ha dicho
void GameWorld::answerWanderer(uint32_t who) {
    RefState *a = ref(who), *him = ref(kWandererRef);
    if (!a || !him || !here(*a) || conversation_ || hooks_.combat->isDead(who) || hooks_.combat->isInCombat(who)) return;
    if (!a->sittingOn) a->rot[2] = std::atan2(him->pos[0] - a->pos[0], him->pos[1] - a->pos[1]), view_.moveRef(who, a->pos, a->rot);
    say(who, kWandererRef, kWandererReply);
}

// De vez en cuando se lo cuenta a quien tenga cerca, si el jugador está para oírlo
void GameWorld::runWanderer(float dt) {
    if ((wandererWait_ -= dt) > 0) return;
    wandererWait_ = 2;
    placeWanderer();
    RefState* a = ref(kWandererRef);
    if (!a || !a->enabled || !here(*a) || conversation_ || inCharGen_ || seatBusy(*a) || hooks_.combat->isDead(a->ref) || hooks_.combat->isInCombat(a->ref) ||
        hooks_.combat->isInCombat(QuestRuntime::kPlayerRef))
        return;
    auto far = [&](const RefState& o) { return std::hypot(o.pos[0] - a->pos[0], o.pos[1] - a->pos[1], o.pos[2] - a->pos[2]); };
    if (far(player()) > 900) return;
    for (const Talk& t : talks_)  // que no hable encima de otro
        if (t.speaker == a->ref || t.target == QuestRuntime::kPlayerRef) return;
    uint32_t who = 0;
    float best = 350;
    for (uint32_t id : actors_) {
        const RefState* o = ref(id);
        if (!o || id == a->ref || !o->enabled || o->creature || hooks_.combat->isDead(id) || far(*o) >= best || inScene(id)) continue;
        best = far(*o), who = id;
    }
    if (far(player()) < 350 && (!who || dice_() % 2)) who = QuestRuntime::kPlayerRef;
    const RefState* to = ref(who);
    if (!to) return;
    if (!a->sittingOn) a->rot[2] = std::atan2(to->pos[0] - a->pos[0], to->pos[1] - a->pos[1]), view_.moveRef(a->ref, a->pos, a->rot);
    say(a->ref, who, kWandererPreach);
    wandererWait_ = 22 + float(dice_() % 20);
}

}  // namespace f3
