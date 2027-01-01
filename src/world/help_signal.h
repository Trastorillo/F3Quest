// La baliza de ayuda en la partida (cooperativo): las dos líneas de la pausa, lo que se le dice al jugador y pasar a la
// partida las balizas encontradas (marca en el mapa y emisora, GameWorld::setFriends). La red, en net/beacons.h. Desde el mapa se
// viaja a la partida del amigo, y desde la pausa se vuelve (friend_visit.h).
// Por internet es la misma baliza: además de la red local, se abre una sala con un código (net/relay.h), que se ve en la pausa;
// el amigo lo escribe, y desde ahí todo va igual.
// Baliza pública: en vez de dar el código, sale en una lista (net/public_list.h) que ve cualquiera; quien la elige entra como si lo
// hubiera escrito. Como es un desconocido, no coge nada sin permiso, no sabe la dirección de la casa hasta que está dentro, y se le puede
// bloquear: los bloqueados se guardan en estas gafas (remember).
// Lo mismo en las gafas (android/main.cpp) y en el PC (f3info red baliza).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "net/look.h"
#include "net/beacons.h"
#include "net/desk.h"
#include "net/public_list.h"
#include "net/relay.h"
#include "net/voice.h"
#include "world/cabin_crew.h"
#include "world/friend_visit.h"

namespace f3 {

class CharacterSystem;
class GameWorld;

// Todos los textos de la baliza, aquí para cambiarlos fácil. SEND y REMOVE están decididos
namespace help_text {
constexpr const char* kSend = "SEND HELP BEACON";
constexpr const char* kRemove = "REMOVE HELP BEACON";
constexpr const char* kDetect = "DETECT LOCAL FRIENDS";  // busca solo en la red local
constexpr const char* kDetectHow = "Searches this Wi-Fi for friends who have sent a help beacon.";
constexpr const char* kSearching = "SEARCHING";
constexpr const char* kEnter = "ENTER FRIEND CODE";
constexpr const char* kConnecting = "CONNECTING";
constexpr const char* kSent = "Help beacon sent. Friends on this Wi-Fi can detect it.";
constexpr const char* kTakenBack = "Help beacon removed.";
constexpr const char* kLooking = "Searching for friend beacons...";
constexpr const char* kNone = "No friend beacons detected.";
constexpr const char* kNoNetwork = "No network. Turn on the Wi-Fi.";
constexpr const char* kNotYet = "You cannot do that yet";
constexpr const char* kVersion = "Another headset was detected, but it has a different version of F3Quest. Update both.";
constexpr const char* kData = "A friend beacon was detected, but it has different game data. Both need the same DLC.";
inline bool isReport(const std::string& name) { return name.compare(0, 13, "LIVE REPORT: ") == 0; }  // la de un Live Report, en el mapa de Port Dev
inline std::string station(const std::string& name) { return isReport(name) ? name : name + " Emergency Frequency"; }  // como las del juego
inline std::string sos(const std::string& name) { return "SOS. This is " + name + ". Requesting help."; }
inline std::string mark(const std::string& name) { return isReport(name) ? name : name + "'s help beacon"; }
inline std::string found(const std::string& name) { return "Friend beacon detected: " + name + ". To go there, press Y, open the World Map and travel to the beacon."; }
inline std::string away(const std::string& name) { return "Friend beacon detected: " + name + ". It is on another map, but you can travel to it from your World Map."; }
inline std::string moved(const std::string& name, bool onMap) { return name + (onMap ? "'s help beacon is back on your map." : "'s help beacon is no longer on your map."); }
inline std::string removed(const std::string& name) { return name + " has removed the help beacon."; }
inline std::string lost(const std::string& name) { return "Signal lost: " + name + "'s help beacon."; }
// Por internet
constexpr const char* kCodeTitle = "FRIEND CODE";  // el del teclado
constexpr const char* kCalling = "Connecting to your friend...";
constexpr const char* kNoServer = "No internet connection. Only friends on this Wi-Fi can detect your help beacon.";
constexpr const char* kNoInternet = "No internet connection. Try again later.";
inline std::string code(const std::string& c) { return "Your friend code is " + c + ". Friends elsewhere can enter it from the pause menu."; }
inline std::string nobody(const std::string& c) { return "No help beacon with the code " + c + "."; }
inline std::string codeFull() { return "Your friend already has company."; }
// Públicas
constexpr const char* kSendPublic = "SEND PUBLIC BEACON";
constexpr const char* kPublic = "PUBLIC";             // al lado de REMOVE HELP BEACON
constexpr const char* kFriends = "SAVED FRIENDS";
constexpr const char* kPublicList = "PUBLIC BEACONS";
constexpr const char* kPublicSent = "Sending a public help beacon. Anyone can see your name, level and location, and come to you. Visitors may see your IP address.";
constexpr const char* kPublicOn = "Your help beacon is now public.";
constexpr const char* kUnlisted = "Your help beacon could not be made public. Try again later.";
constexpr const char* kPublicNone = "NO PUBLIC BEACONS RIGHT NOW";
constexpr const char* kPublicFailed = "NO INTERNET CONNECTION";
constexpr const char* kPublicGone = "That help beacon is no longer there.";
constexpr const char* kUnblock = "UNBLOCK ALL PLAYERS";
constexpr const char* kUnblocked = "All players are unblocked.";
constexpr const char* kMayTake = "VISITOR CAN TAKE & UNLOCK";
constexpr const char* kAskFirst = "Your friend has to give you permission first.";
inline std::string answering(const std::string& name) { return "Connecting to " + name + "..."; }
inline std::string level(int n) { return "LEVEL " + std::to_string(n); }
inline std::string wants(const std::string& name) { return name + " wants to take items, open locks or use terminals. You can allow it from the pause menu."; }
inline std::string allowed(const std::string& name, bool yes) { return name + (yes ? " can now take items, open locks and use terminals in your game." : " can no longer take items, open locks or use terminals in your game."); }
inline std::string block(const std::string& name) { return "BLOCK " + name; }
inline std::string blocked(const std::string& name) { return name + " is blocked and cannot come back."; }
// El nombre de Meta, para seguirse y usar el chat de voz de las gafas
constexpr const char* kShareMeta = "SHARE MY META NAME";
constexpr const char* kMetaTitle = "YOUR META USERNAME";  // el del teclado
constexpr const char* kMetaBad = "That is not a valid Meta username.";
inline std::string onMeta(const std::string& name) { return name + " ON META"; }  // en la pausa, y al lado, cómo se llama allí
inline std::string metaLine(const std::string& meta) { return "META NAME: " + meta; }
inline std::string metaSent(const std::string& name, const std::string& meta) { return name + " can now see your Meta name: " + meta + "."; }
inline std::string metaOf(const std::string& name, const std::string& meta) {
    return name + "'s Meta name is " + meta + ". To use the headset's voice chat, press the Meta button, search for it in Chats and follow it.";
}
// Chat de voz
constexpr const char* kVoice = "VOICE CHAT";
constexpr const char* kMic = "MICROPHONE";
constexpr const char* kVoiceHow = "You only hear each other when both have it on. Your voice is never recorded.";
constexpr const char* kMicDenied = "F3Quest cannot use the microphone. Allow it in your headset settings, in the app permissions.";
constexpr const char* kMicFailed = "The microphone is not available. You can still hear your friend.";
inline std::string voiceOf(const std::string& name) { return name + "'S VOICE CHAT"; }
inline std::string voiceBoth(const std::string& name) { return "Voice chat with " + name + " is on."; }
inline std::string voiceWaiting(const std::string& name) { return "Voice chat is on. " + name + " has to turn it on from the pause menu too."; }
inline std::string voiceAsks(const std::string& name) { return name + " wants to talk. Turn on Voice Chat from the pause menu."; }
inline std::string voiceOff(const std::string& name) { return name + " has turned off voice chat."; }
inline std::string voiceOld(const std::string& name) { return name + " needs F3Quest 1.8 for voice chat."; }
// Live Report: el jugador
constexpr const char* kLive = "LIVE REPORT";
constexpr const char* kLiveCancel = "CANCEL LIVE REPORT";
constexpr const char* kLiveHow = "The Port Dev is playing now. Ask them to come and look at a bug in your game.";
constexpr const char* kLiveAsk = "Send a Live Report?\n\nThe Port Dev will be able to join your game to look at the bug. They will see your character name, level, location and game version, and may see your IP address. The end of your technical log will be sent. You can end the visit at any time.";
constexpr const char* kLiveYes = "Send Live Report";
constexpr const char* kLiveSending = "Sending your Live Report...";
constexpr const char* kLiveSent = "Live Report sent. Stay near the bug: the Port Dev will come as soon as possible.";
constexpr const char* kLiveBusy = "The Port Dev is busy with another report. Try again later.";
constexpr const char* kLiveClosed = "The Port Dev is not available right now.";
constexpr const char* kLiveNo = "The Port Dev couldn't make it this time.";
constexpr const char* kLiveOff = "The Port Dev has disconnected.";
constexpr const char* kLiveOver = "Live Report finished. Thank you.";
constexpr const char* kLiveCancelled = "Live Report cancelled.";
constexpr const char* kLiveVersion = "The Port Dev has a different version of F3Quest. Update yours to send a Live Report.";
constexpr const char* kLiveData = "The Port Dev has different game data and cannot join your game.";
constexpr const char* kLiveOffline = "No internet connection. Your Live Report was not sent.";
inline std::string liveWait(int minutes) { return "You can send another Live Report in " + std::to_string(minutes) + (minutes == 1 ? " minute." : " minutes."); }
constexpr const char* kLiveComing = "The Port Dev is on the way.";
inline std::string liveHere(const std::string& name) { return name + " is here to look at the bug. They can only look: nothing in your game will change. Voice Chat is in the pause menu."; }
// Y Port Dev
constexpr const char* kReports = "LIVE REPORTS";
constexpr const char* kReportGo = "GO TO";
constexpr const char* kReportNo = "DISMISS LIVE REPORT";
constexpr const char* kReportBlock = "BLOCK THIS PLAYER'S REPORTS";
constexpr const char* kReportUnblock = "UNBLOCK ALL REPORTERS";
constexpr const char* kReportGone = "The Live Report is no longer there.";
constexpr const char* kDevAway = "Go back to your game first.";
constexpr const char* kLookOnly = "You are only looking around in this game.";
constexpr const char* kBadKey = "The server does not recognise this Port Dev key.";
inline std::string reportFrom(const std::string& name, int level, const std::string& place) {
    return "Live Report from " + name + ", level " + std::to_string(level) + (place.empty() ? "" : ", " + place) + ". Answer it from PORT DEV in the pause menu, or from your World Map.";
}
// Sitio para uno o para dos
constexpr const char* kHowMany = "How many players can join your game at the same time?\n\nYour help beacon stays active until your game is full.";
constexpr const char* kOne = "One player";
constexpr const char* kTwo = "Two players";
constexpr const char* kRoomLeft = "ROOM FOR ONE MORE PLAYER";  // en la pausa, y al lado, el código
constexpr const char* kStillOpen = "Your help beacon is still active. One more player can join you.";
constexpr const char* kThirdThere = "One player is already there. There is room for you too.";  // en la lista de públicas
inline std::string both(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : a + " and " + b; }
inline std::string alsoHere(const std::string& name) { return name + " is in this game too. Your compass and map show where they are."; }
inline std::string otherLeft(const std::string& name) { return name + " has left this game."; }
inline std::string voiceNew(const std::string& name) { return "Voice chat is now off, because " + name + " has joined. You can turn it on again from the pause menu."; }
// Viajar a su partida. kBack está decidido
constexpr const char* kBack = "BACK TO MY OWN BUSINESS";
// Con quién se va. El propio vuelve con lo que gane; el otro es solo para esto
inline std::string who(const std::string& name) {
    return "Who will travel to " + name + "'s game?\n\nYour own character brings everything back to your game. Your traveler only visits other players, and keeps their level and items from one visit to the next.";
}
inline std::string own(const std::string& me, int level) { return me + ", level " + std::to_string(level); }
inline std::string traveler(const std::string& me, int level) { return me.empty() ? "New traveler" : me + (level > 0 ? ", level " + std::to_string(level) : "") + " (traveler)"; }
constexpr const char* kCancel = "Cancel";
// La primera vez, antes de los menús de hacer el personaje del online
constexpr const char* kMakeHero = "Create your traveler, the character you will use only in other players' games.";
constexpr const char* kHome = "Back to your own business.";
constexpr const char* kNotNow = "You cannot travel to your friend right now";
constexpr const char* kVisitVersion = "Your friend has a different version of F3Quest. Update both.";
constexpr const char* kVisitData = "Your friend has different game data. Both need the same DLC.";
constexpr const char* kFailed = "You could not travel to your friend.";
constexpr const char* kDoor = "Your friend has to go through this door first. You will follow.";
// Puertas y ordenadores (friend_use.cpp)
constexpr const char* kUnlocked = "Unlocked. Your friend has to go through this door first.";
constexpr const char* kHostBusy = "Your friend is busy right now. Try again in a moment.";
constexpr const char* kNoReply = "Your friend's game is not responding.";
// Coger y dejar cosas allí (friend_items.h)
constexpr const char* kStays = "This has to stay in your friend's game.";
constexpr const char* kNotHere = "You cannot leave this in your friend's game.";
// El Vertibird (cabin_crew.h)
constexpr const char* kLockerFriends = "Only players the host has saved as friends can open this locker.";
inline std::string wantsLocker(const std::string& name) { return name + " wants to open the Vertibird locker. Only your saved friends can. ADD FRIEND is in the pause menu."; }
inline std::string wantsControls(const std::string& name) { return name + " would like to fly. You can give them the controls in SEATS AND LOCKER."; }
inline std::string far(const std::string& name) { return name + " (not on this map)"; }
inline std::string elsewhere(const std::string& name) { return mark(name) + " (not on this map)"; }
inline std::string traveling(const std::string& name) { return "Traveling to " + name + "..."; }
inline std::string waiting(const std::string& name) { return name + " is busy. You will travel as soon as possible."; }
inline std::string noAnswer(const std::string& name) { return name + " is not responding."; }
inline std::string full(const std::string& name) { return name + " already has company."; }
inline std::string closed(const std::string& name) { return "You cannot travel to " + name + " right now"; }
inline std::string arrived(const std::string& name) { return "You are now in " + name + "'s game. Your compass and map show where they are."; }
inline std::string ended(const std::string& name) { return name + " has ended the visit. You are back in your own game."; }
inline std::string cut(const std::string& name) { return "Connection to " + name + " lost. You are back in your own game."; }
constexpr const char* kFell = "You were defeated. You are back in your own game.";
inline std::string fell(const std::string& name) { return name + " was defeated and has left your game. Your help beacon is still active."; }
inline std::string here(const std::string& name) { return name + " has come to help you. Your compass and map show where they are."; }
inline std::string coming(const std::string& name) { return (name.empty() ? "Someone" : name) + " is answering your help beacon."; }  // aún no ha llegado
inline std::string left(const std::string& name, bool both = false) { return name + (both ? " have left your game." : " has left your game."); }
inline std::string dropped(const std::string& name) { return "Connection lost: " + name + " has left your game."; }
}  // namespace help_text

// Cuánto se oye al amigo: entero hasta 5 m, y de lejos, la mitad
float voiceGain(const float from[3], const float at[3]);

struct ActorLook;
class EsmFile;
bool npcLook(const EsmFile& esm, const std::string& who, f3net::Look& out);  // la cara y la ropa de un personaje del juego (NPC_ o ACHR)
ActorLook lookOf(const f3net::Look& l);  // para montar su cuerpo (buildPlayerBody)

class HelpSignal {
public:
    // Pone las dos líneas en la pausa
    void attach(CharacterSystem& cs);
    void setup(const f3net::Beacons::Config& c, const std::string& version = "") { data_ = c.data, version_ = version, net_.setup(c), visit_.setup(version, c.data), visit2_.setup(version, c.data); }

    // Por internet. server: "wss://...", o vacío: solo la red local, y en la pausa no sale nada de esto. Antes que attach()
    // list: otra conexión, para ver las balizas públicas; nullptr, sin ellas. net: para hablarse sin pasar por él cuando los routers dejan; nullptr, siempre por él
    void online(std::unique_ptr<f3net::Pipe> pipe, const std::string& server, std::unique_ptr<f3net::Datagrams> net = nullptr, std::unique_ptr<f3net::Pipe> list = nullptr, const std::string& stun = f3net::kStunHost, std::unique_ptr<f3net::Pipe> desk = nullptr,
                // y para la segunda plaza de la sala, otras dos; sin ellas, por internet solo viene uno
                std::unique_ptr<f3net::Pipe> second = nullptr, std::unique_ptr<f3net::Datagrams> secondNet = nullptr) {
        relay2_.setup(std::move(second), server), relay2_.direct(std::move(secondNet), stun);
        relay_.setup(std::move(pipe), server), relay_.direct(std::move(net), stun), list_.setup(std::move(list), server);
        desk_.setup(std::move(desk), server);
    }
    // Estas gafas son las de Port Dev: su clave. Después de attach(). El modo empieza apagado: hasta encenderlo es un jugador como los demás, y la
    // clave no sale de las gafas. devMode: false, ahora no se puede apagar (está en la visita de un Live Report)
    void portDev(const std::string& key);
    bool devMode(bool on);
    bool devOn() const { return devOn_; }
    std::function<void(bool on)> devChanged;
    // Live Report. liveReport: 0, no se puede; 1, sí; 2, ya se ha enviado
    int liveReport();
    void toggleLiveReport();                     // pregunta antes de enviarlo
    bool debugVisit() const { return (reporting_ && visit_.guestHere() && relay_.friendDev()) || (debug_ && visit_.away()); }
    const f3net::Desk& desk() const { return desk_; }
    void goToReport();
    // Con qué aspecto se le ve en esas visitas: alguien del juego bien vestido, o su personaje
    std::string avatar() const;
    void nextAvatar();
    std::function<std::string()> about, logTail;  // el jugador: versión y modo de imagen, y el final de su registro
    void askThere(int mark, uint32_t ref);       // Port Dev: cómo está ref allí. Llega en marked
    std::function<void(int mark, const std::string& text)> marked;
    std::function<void(const std::string& name, const std::string& about, const std::string& log)> playerLog;
    const f3net::Relay& relay() const { return relay_; }
    // Dónde se guarda quién son estas gafas (un número al azar) y a quién se ha bloqueado
    void remember(const std::string& file);
    bool isPublic() const { return public_; }
    void togglePublic(bool two = false);         // como toggle(), a la vista de cualquiera
    void askGuests(bool open);                   // las de la pausa: pregunta para cuántos es, y la lanza; o la quita
    bool forTwo() const { return two_; }
    void lookPublic() { list_.look(f3net::publicList(data_), relay_.key()); }
    void answerPublic(size_t i);                 // al código de esa
    const f3net::PublicList& publicList() const { return list_; }
    // Los que están con uno son el 0 y, si hay otro, el 1. El anfitrión: cada uno en su plaza; un invitado: el anfitrión y el otro invitado
    bool isStranger(int i = 0) const { return (public_ || reporting_) && at(i).guestHere(); }
    bool together() const { return visit_.together() || visit2_.together(); }
    bool guestHere() const { return visit_.guestHere() || visit2_.guestHere(); }
    bool linked() const { return visit_.link().friendId() || visit2_.link().friendId(); }  // hay con quién hablar
    std::string friendName(int i) const;                      // vacío: no hay nadie
    bool friendPose(int i, f3net::Pose& out) const;           // si está a la vista
    bool friendPlace(int i, f3net::Pose& out) const;          // aunque no lo esté
    bool friendIsDev(int i) const { return at(i).friendIsDev(); }
    void allowItems(bool yes);
    void block(int i = 0);                       // echa a ese visitante, y no vuelve
    void unblockAll();
    const std::vector<std::pair<std::string, std::string>>& blocked() const { return blocked_; }  // quién y su nombre
    void enterCode();                            // pide el código con el teclado
    void joinCode(const std::string& typed);     // busca la baliza de ese código
    // Quien elige una baliza de la lista viaja en cuanto se la encuentra. false: espera a que la busque en el mapa, como hasta la 1.4.1
    bool goAtOnce = true;
    std::function<void(std::function<void(const std::string&)> done)> askCode;  // el teclado. No llama si se cancela

    // El nombre de Meta: se escribe una vez, se guarda en estas gafas y solo se le enseña a quien está de visita cuando se pide
    void shareMeta();
    const std::string& friendMeta(int i = 0) const { return seats_[i].friendMeta; }  // el que ha enseñado el otro
    std::function<void(const std::string& now, std::function<void(const std::string&)> done)> askMeta;  // el teclado. No llama si se cancela

    // Chat de voz con quien se está. Apagado mientras no se pide; con los amigos se recuerda, y con un desconocido, nunca
    enum class Mic { kOff, kOn, kAsking, kDenied, kFailed };
    std::function<Mic(bool want)> microphone;      // en cada fotograma: si tiene que estar abierto, y cómo está
    std::function<size_t(int16_t* out, size_t most, int& rate)> hearMic;  // lo que se ha oído desde la última vez, en mono
    void toggleVoice();
    void toggleMic() { micOn_ = !micOn_; }
    bool voiceOn() const { return voice_; }        // el propio
    bool voiceLinked() const { return hears(0) || hears(1); }  // con alguno
    bool micLive() const { return mic_ == Mic::kOn; }
    bool talking() const { return sender_.talking(); }
    const std::shared_ptr<f3net::VoicePlayer>& friendVoice(int i = 0) const { return seats_[i].player; }  // lo que dice, para el sonido

    void toggle(bool two = false);  // lanza la baliza, para uno o para dos, o la quita
    void detect();       // busca las de los amigos
    // En cada fotograma, también con la pausa o el Pip-Boy abiertos. w: nullptr mientras no hay partida (cargando): la
    // baliza sigue donde estaba, y lo encontrado se le da a la partida nueva
    // ready y mine, como en FriendVisit::update
    void update(double now, GameWorld* w, bool ready = true, const f3net::Pose* mine = nullptr);
    void close() { visit_.close(); visit2_.close(); net_.close(); relay2_.leave(); relay_.leave(); two_ = otherHere_ = false; wantBeacon_ = 0; list_.stop(); desk_.stop(); debug_ = reporting_ = wantReport_ = false; friends_ = 0; public_ = stranger_ = asking_ = false, goUntil_ = -1; if (microphone) microphone(false); }
    bool busy() const { return net_.busy() || visit_.busy() || visit2_.busy() || relay_.active() || desk_.serving(); }
    bool travelTo(uint32_t id);  // a la partida de ese amigo (FriendMark::id): pregunta con qué personaje. false: no se puede, y ya se ha dicho
    void goBack();               // cada uno a lo suyo: el invitado vuelve, o el anfitrión se queda solo
    // Quién va en cada asiento del Vertibird. aboard: el jugador. En cada fotograma, también jugando solo
    void updateCabin(double now, bool aboard);
    CabinCrew& crew() { return crew_; }
    FriendVisit& visit() { return visit_; }
    const FriendVisit& visit() const { return visit_; }
    const FriendVisit& secondVisit() const { return visit2_; }
    // Cómo es el otro, para pintarlo: nullptr si no lo ha dicho (una versión de antes) o no hay nadie. lookNumber cambia con cada uno
    const f3net::Look* friendLook(int i = 0) const { return !friendName(i).empty() && seats_[i].lookNumber ? &seats_[i].look : nullptr; }
    uint32_t lookNumber(int i = 0) const { return seats_[i].lookNumber; }
    const f3net::Beacons& net() const { return net_; }

    std::function<void(const std::string&)> tell;  // aviso al jugador
    std::function<void()> changed;                 // hay que repintar el Pip-Boy (como mucho, cada segundo)
    std::function<void(const std::string&)> log;

private:
    bool mine(GameWorld& w, f3net::Beacon& out) const;
    void say(const std::string& s) const { if (tell) tell(s); }
    void news(int i, FriendVisit::News n, const std::string& why);
    FriendVisit& at(int i) { return i ? visit2_ : visit_; }
    const FriendVisit& at(int i) const { return i ? visit2_ : visit_; }
    f3net::Relay& room(int i) { return i ? relay2_ : relay_; }
    const f3net::Relay& room(int i) const { return i ? relay2_ : relay_; }
    std::string everyone() const { return help_text::both(friendName(0), friendName(1)); }
    // Lo de cada uno
    struct Seat {
        f3net::Look look;
        uint32_t lookNumber = 0;
        std::vector<uint8_t> toldLook;            // el propio, tal como se le ha contado
        std::shared_ptr<f3net::VoicePlayer> player = std::make_shared<f3net::VoicePlayer>();
        bool hearing = false;                     // se le puede oír, y ya se ha dicho
        int heardVoice = -1;                      // lo último que se ha sabido de su chat de voz
        uint32_t voiceWith = 0;
        double voiceSaid = -100;
        std::string friendMeta, metaIn;
        bool metaSent = false;
        double metaAt = -100;
        std::string toldWho;                      // quién se ha dicho que viene, y cuándo
        double toldAt = -100;
        std::string allowed;                      // el desconocido que puede coger cosas
        double idleAt = 0, wantedAt = -100;
        // Lo que se le ha contado a este del otro invitado
        uint32_t self = 0, other = 0, otherLook = 0;
        int otherVoice = -1;
    } seats_[2];
    CabinCrew crew_;
    double lockerAt_[2] = {-100, -100};
    void hearComing(int i);
    void passOther();                             // el anfitrión, a cada invitado
    void hearOther();                             // el invitado
    bool hears(int i) const;                      // su voz y la propia, puestas
    void askHowMany(double now);
    void closeDoors() { visit_.closeDoor(), visit2_.closeDoor(); }
    int wantBeacon_ = 0;                          // 1, de ayuda; 2, pública: falta preguntar para cuántos
    double beaconUntil_ = -1;
    bool two_ = false;                            // la baliza propia es para dos
    std::string secondOf_;                        // el código de la sala en la que está abierta la segunda plaza
    std::vector<std::string> kicked_;             // han ocupado un sitio sin venir
    bool otherHere_ = false;                      // el invitado: hay otro
    std::string otherName_;
    int otherVoice_ = 0;

    void updateOnline(double now);
    void goToBeacon(double now);
    void askWho(double now);
    void leaveFor(uint32_t id, const std::string& name, bool own);
    bool asking_ = false;                         // falta preguntar, en cuanto no haya otro menú delante
    uint32_t askFor_ = 0;
    std::string askName_;
    double askUntil_ = -1;
    void send(bool open, bool two);
    void join(const std::string& code);
    std::string card(GameWorld& w, const f3net::Beacon& b) const;
    void write() const;
    bool saved(const std::string& who) const;
    void changeFriend(const std::string& who, const std::string& name);
    void updateMeta();
    void updateVoice(double now);
    bool withStranger(int i) const { return at(i).link().friendRelayed() && (public_ || stranger_ || reporting_) && !saved(room(i).friendWho()); }
    f3net::VoiceSender sender_;
    bool voice_ = false, voiceKept_ = false, micOn_ = true;
    Mic mic_ = Mic::kOff, micSaid_ = Mic::kOff;
    void updateLook(double now);
    uint32_t looks_ = 0;
    std::vector<uint8_t> myLook_;
    double lookAt_ = -100;
    std::map<std::string, std::string> contacts_, metas_;  // metas_: su nombre de Meta, si lo han enseñado
    std::string meta_;
    static constexpr size_t kContacts = 50;

    static constexpr size_t kMostBlocked = 100;   // como en servidor/salas.js
    static constexpr double kIdler = 180;         // s que puede estar alguien en la sala pública sin venir
    CharacterSystem* cs_ = nullptr;
    f3net::PublicList list_;
    f3net::Desk desk_;
    static constexpr uint32_t kReportMark = 0xF3DE0001;  // la baliza del Live Report en el mapa de Port Dev
    void launchReport();
    void endReport(const std::string& why);
    bool debugVisitor() const { return debug_ && visit_.away(); }
    void updateReports(double now);
    void devRows();
    bool dev_ = false, serveOn_ = true, playing_ = false;  // Port Dev: con clave, atiende, y ya ha entrado en una partida
    bool debug_ = false;                          // Port Dev va a un Live Report, o está en él
    std::string devKey_;
    bool devOn_ = false;       // el modo; dev_, además, con servidor
    bool badKeySaid_ = false;
    size_t avatar_ = 0;
    int avatarReady_ = -1;                        // el de avatarLook_
    f3net::Look avatarLook_;
    std::string told_;                            // sala del último que se ha anunciado
    bool wantReport_ = false, reporting_ = false, devCame_ = false, logSent_ = false;  // el jugador
    double wantUntil_ = -1;
    std::string theirAbout_;
    std::vector<std::string> theirLog_;
    std::string file_, id_;
    std::vector<std::pair<std::string, std::string>> blocked_;
    static constexpr double kGoing = 15;          // s buscando la baliza elegida para ir a ella
    double goUntil_ = -1;
    std::string answered_;                        // el de la lista al que se va
    bool public_ = false, stranger_ = false;      // la baliza propia; y la del amigo
    bool unlisted_ = false;                       // ya se ha dicho que no cabe
    double cardAt_ = -100, secondAt_ = -100;      // secondAt_: la última vez que estaba abierta la segunda plaza
    double homeAt_ = -1;                          // ha vuelto a su partida: la sala se deja al poco, que llegue la despedida

    f3net::Relay relay_, relay2_;  // antes que quien los usa: se cierran después. relay2_ y visit2_: la segunda plaza, solo del anfitrión
    f3net::Beacons net_;
    FriendVisit visit_, visit2_;
    FriendTrades trades_{visit_.items(), visit2_.items()};
    std::string typed_;
    double usedAt_ = 0;   // la última vez que hizo falta la sala del amigo
    GameWorld* world_ = nullptr;
    double now_ = 0, drawnAt_ = 0;
    size_t friends_ = 0;
    std::map<uint32_t, uint32_t> place_;  // baliza -> dónde estaba al mirar si sale en el mapa
    std::map<uint32_t, bool> onMap_;
    uint32_t mapOf_ = 0;
    uint32_t data_ = 0;
    std::string version_;
};

}  // namespace f3
