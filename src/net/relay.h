// Por internet: las dos gafas entran en una sala de un servidor (servidor/salas.js) y él pasa a cada una lo que dice la otra.
// Va por debajo de Udp: para la baliza y para el enlace, el otro es una dirección más (kRelayIp). Quien abre la sala lleva un
// código de cinco letras, y quien lo escribe entra. En cuanto se puede, lo que se dicen va directo de unas gafas a otras (direct.h) y
// el servidor se queda mirando; si se corta, vuelve a pasar por él. Todo en el hilo que llama a update(), y nada espera.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net/direct.h"

namespace f3net {

constexpr size_t kCodeLetters = 5;
// Sin vocales, para que no salgan palabras
constexpr const char* kCodeAlphabet = "BCDFGHJKLMNPQRSTVWXYZ";
// Lo escrito, en mayúsculas y sin espacios; vacío si no puede ser un código
std::string cleanCode(const std::string& typed);

// La conexión con el servidor (WebSocket): en las gafas, android/java RelaySocket; en el PC, tools/relay_pc.h
class Pipe {
public:
    enum class State { kClosed, kOpening, kOpen };
    struct Message { bool text = false; std::vector<uint8_t> bytes; };
    virtual ~Pipe() = default;
    // Ninguna espera. open() cierra la de antes
    virtual void open(const std::string& url, const std::string& role, const std::string& key) = 0;
    virtual void close() = 0;             // después de enviar lo pendiente
    virtual State state() = 0;
    virtual int why() = 0;                // cerrada: lo que ha contestado el servidor (404, 409...), o 0 si es la red
    virtual bool send(const std::vector<uint8_t>& bytes) = 0;  // false: hay demasiado esperando, y se pierde
    virtual bool receive(Message& out) = 0;
};

class Relay {
public:
    static constexpr size_t kChannels = 2;      // 0: balizas; 1: enlace
    static constexpr double kFlush = 0.045;     // s que se junta lo que sale, en un mensaje: los del servidor están contados
    static constexpr size_t kBiggest = 16000;   // bytes por mensaje
    static constexpr double kStay = 60;         // s intentando volver a la sala de un amigo
    enum class Event {
        kIn,          // dentro. El que abre: con el código code()
        kNoServer,    // no se llega al servidor. El que abre sigue intentándolo
        kNobody,      // nadie con ese código
        kFull,        // el amigo ya está con otro
        kUnlisted,    // pública, pero no cabe en la lista
        // Live Report (report): lo que contesta el servidor
        kReportOk, kReportBusy, kReportClosed,
        kReportOther, // Port Dev no tiene los mismos datos o protocolo
        kReportWait,  // hace poco que se envió otro: reportWait()
        kReportNo,    // no ha podido ser, o ya ha acabado
        kReportOff,   // Port Dev se ha ido
        kHere         // ha entrado alguien: friendWho(). Solo a quien abre
    };

    ~Relay() { leave(); }
    // server: "wss://..." sin barra al final; vacío: no hay partidas por internet
    void setup(std::unique_ptr<Pipe> pipe, const std::string& server) { leave(); pipe_ = std::move(pipe), server_ = server; }
    // Y directo, si los routers dejan. stun: a quién preguntar la dirección propia vista desde fuera
    void direct(std::unique_ptr<Datagrams> net, const std::string& stun) { direct_.setup(std::move(net), stun); }
    // false: que el otro no llegue a saber la dirección de esta casa. Con desconocidos, hasta que empieza la visita
    void allowDirect(bool on) { allowed_ = on; }
    // 32 cifras hexadecimales que son siempre las mismas en estas gafas; el otro solo ve un resumen (friendWho)
    void identity(const std::string& id) { id_ = id; }
    const std::string& friendWho() const { return who_; }  // vacío: aún no ha entrado nadie
    // La clave de Port Dev (world/bug_marks.h): el servidor la mira y le dice al otro que es él. Solo se envía cifrada, o a este mismo equipo
    void dev(const std::string& key) { devKey_ = key; }
    bool friendDev() const { return dev_; }                // quien está en la sala es Port Dev: lo dice el servidor
    std::string devKey();                                  // key() con la clave detrás, si se puede enviar
    std::string key();
    // Baliza pública: lo que se enseña en la lista (public_list.h), como lo quiere servidor/salas.js. Vacía: no es pública
    void publish(const std::string& card) { card_ = card; }
    // Live Report, con la sala ya abierta (host): mientras dure solo entra Port Dev. Se retira al salir
    void report(const std::string& card) { report_ = card, reportAt_ = -1; }
    int reportWait() const { return reportWait_; }         // minutos
    bool isDirect() const { return direct_.up(); }
    bool available() const { return pipe_ && !server_.empty(); }

    void host();                          // abre una sala
    // Sitio para otro invitado (seat 1 o 2) en la sala que ya ha abierto first (servidor/salas.js, /third y /fourth). Es otra conexión, con lo
    // suyo aparte
    void hostSeat(const Relay& first, int seat);
    int seat() const { return seat_; }
    bool join(const std::string& code);   // false: no es un código
    void leave();
    bool active() const { return role_ != kNone; }
    bool hosting() const { return role_ == kHost; }
    bool joined() const { return role_ == kGuest; }
    bool in() const { return in_; }
    const std::string& code() const { return code_; }  // el propio, solo si ya se puede dar; o el del amigo
    bool friendHere() const { return (in_ && other_) || direct_.up(); }

    void update(double now);              // antes que quien lo usa
    void flush(double now, bool all = false);  // y después
    std::vector<Event> takeEvents() { return std::move(events_); }

    // Para Udp
    size_t send(size_t channel, const std::vector<uint8_t>& data, bool sure = false);  // sure: por el servidor, aunque haya conexión directa
    bool receive(size_t channel, std::vector<uint8_t>& out);
    void clear(size_t channel) { inbox_[channel].clear(); }

    struct Stats { uint64_t out = 0, in = 0, outBytes = 0, inBytes = 0, lost = 0, direct = 0; };
    const Stats& stats() const { return stats_; }  // mensajes del servidor; direct, paquetes sin él
    std::function<void(const std::string&)> log;

private:
    enum Role { kNone, kHost, kGuest } role_ = kNone;
    void start(Role r, const std::string& code, int seat = 0);
    void connect();
    void failed(double now);
    void take(const std::vector<uint8_t>& m);
    void keep(size_t channel, std::vector<uint8_t> data);
    void batch(size_t channel, const std::vector<uint8_t>& data);
    void talk(double now);
    void say(const std::string& s) const { if (log) log(s); }

    static constexpr size_t kOffers = kChannels;  // canal de la sala para presentarse
    static constexpr uint8_t kCard = 3;           // primer byte del mensaje con la ficha: es para el servidor
    static constexpr uint8_t kReport = 4;         // y con el Live Report
    static constexpr double kCardEvery = 10, kCardAgain = 300;  // s: si cambia, y si no
    void showCard(double now);
    void showReport(double now);

    std::unique_ptr<Pipe> pipe_;
    Direct direct_;
    std::string server_, wanted_, code_, key_, id_, who_, card_, shown_, devKey_, report_;
    bool dev_ = false;
    int seat_ = 0;                                // qué plaza es. Un invitado prueba la siguiente si está ocupada
    int reportWait_ = 0;
    double reportAt_ = -1;
    bool in_ = false, other_ = false, been_ = false, trying_ = false, told_ = false;
    bool allowed_ = true;
    double cardAt_ = -1;
    double retryAt_ = -1, outSince_ = -1, flushAt_ = 0, wait_ = 0;
    std::vector<uint8_t> batch_;
    std::deque<std::vector<uint8_t>> inbox_[kChannels];
    std::vector<Event> events_;
    Stats stats_;
};

}  // namespace f3net
