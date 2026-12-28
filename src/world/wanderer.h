// Trastorillo: el autor de F3Quest, de vagabundo por Megaton. Dice que él ha creado el mundo, y los vecinos lo toman por loco. No es del juego, es de F3Quest: ha perdido
// sus figuras de origami (world/origami.h) y da un kit para la servoarmadura por cada tres encontradas. Habla sin voz, con
// subtítulos. Sus registros (persona y paseo) están en data/own_records.h; sus frases, aquí. Lo que hace, en GameWorld.
#pragma once
#include <cstdint>
#include <string>

namespace f3 {

class QuestDb;

// Todo lo suyo empieza por F3, como lo demás que es de F3Quest
constexpr uint32_t kWandererRef = 0xF3000820;  // él, en el mundo
constexpr uint32_t kWandererQuest = 0xF3000821;
constexpr uint32_t kWandererPreach = 0xF3000830;   // lo que va diciendo por ahí
constexpr uint32_t kWandererFigures = 0xF3000831;  // "About your origami figures..."
constexpr uint32_t kWandererWorld = 0xF3000832;    // "Did you really create the world?"
constexpr uint32_t kWandererCoffee = 0xF3000833;   // "Can I buy you a coffee?"
constexpr uint32_t kWandererOpen = 0xF3000834;     // y sus dos respuestas
constexpr uint32_t kWandererLater = 0xF3000835;
constexpr uint32_t kWandererReply = 0xF3000836;    // lo que le contestan los vecinos
constexpr uint32_t kWandererWho = 0xF3000837;      // y lo que opinan de él: "Who's the man who says he made the world?"
constexpr uint32_t kWandererPorts = 0xF3000838;    // "Have you made any other worlds?": los otros ports del autor
constexpr uint32_t kWandererPortsOpen = 0xF3000839;  // y sus dos respuestas
constexpr uint32_t kWandererPortsLater = 0xF300083A;
constexpr uint32_t kWandererClue = 0xF300083B;     // "Can you give me a clue?"
constexpr uint32_t kWandererLines = 0xF3000840;    // desde aquí, frases (WandererLine)

enum WandererLine : uint32_t {
    kMeet = kWandererLines, kHasKits, kHello1, kHello2, kHello3,
    kGiveKits, kAllDone, kNoneYet, kSomeFound,
    kWorldLine, kCoffeeAsk, kCoffeeOpen, kCoffeeLater,
    kPreachFirst,  // y las siguientes: lo que dice al pasar
    kPortsAsk = kWandererLines + 0x20, kPortsOpen, kPortsLater,
    kClueFirst,  // y las siguientes: una pista por figura, en el orden de kClues (wanderer.cpp). Hasta kReplyFirst
    kReplyFirst = kWandererLines + 0x40,    // las de cualquiera; las de los demás, en el orden de kNeighbours
    kRetortFirst = kWandererLines + 0x80,
    kOpinionFirst = kWandererLines + 0xC0,
};

// La ballena (world/whale.h): "About the paper whale...", y las cifras que se le dicen
constexpr uint32_t kWandererWhale = 0xF3000900;
constexpr uint32_t kWhaleMine = 0xF3000910;    // + la cifra; + 10, "I didn't see it."
constexpr uint32_t kWhaleTheirs = 0xF3000920;  // igual, la del amigo
enum WhaleLine : uint32_t {
    kWhaleLines = 0xF3000A00,
    kWhaleTale = kWhaleLines, kWhaleAsk, kWhaleDone, kWhaleRiddleMine, kWhaleRiddleTheirs,
    kWhaleHeard = kWhaleLines + 0x10,  // + la cifra propia
    kWhaleWrong = kWhaleLines + 0x20,  // + la del amigo
    kWhaleYes = kWhaleLines + 0x30,    // + la del amigo, si las dos están bien
};
std::string whaleRiddle(int digit);

inline bool isWhaleLine(uint32_t info) { return info >= kWhaleLines && info < kWhaleLines + 0x40; }
inline bool isWandererLine(uint32_t info) { return (info >= kWandererLines && info < kWandererLines + 0x100) || isWhaleLine(info); }

// Al leer las misiones del juego: su "misión" (sin nombre: no sale en el Pip-Boy), sus temas y sus frases
void addWandererDialogue(QuestDb& db, uint32_t greeting);

struct WandererState {
    std::string version;  // la de F3Quest
    int found = 0, all = 0, kits = 0;  // figuras encontradas, las que hay y kits por entregar
    int mine = 0, theirs = 0;          // las cifras de la ballena
};
// Las pistas, en el orden en que las da: las de Megaton, las primeras
int wandererClues();
const char* wandererClueFigure(int i);
std::string wandererText(const std::string& line, const WandererState& s);

// La versión del programa, que la dice él. La pone main.cpp
std::string& programVersion();

}  // namespace f3
