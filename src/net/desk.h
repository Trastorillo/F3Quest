// Live Report (servidor/salas.js, Desk). El jugador pregunta al abrir la pausa si Port Dev está jugando y libre; se envía por su sala
// (Relay::report). Port Dev, con su clave, tiene una conexión abierta mientras juega: así el servidor sabe que está, y por ella le
// llega el único que puede haber. Todo en el hilo que llama a update(), y nada espera.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

#include "net/relay.h"

namespace f3net {

struct LiveReport {
    std::string code, who, name, place, version;  // code: el de su sala; who: el de Relay::friendWho
    int level = 1;
    uint32_t space = 0;                           // dónde está, como Beacon::place y pos
    float pos[3] = {0, 0, 0};
};
bool readReport(const std::string& line, LiveReport& out);

class Desk {
public:
    static constexpr double kEvery = 300;      // s: como mucho se pregunta cada tanto
    static constexpr double kPatience = 12;
    static constexpr double kLongestWait = 60;
    enum class Status { kClosed, kBusy, kOpen };

    void setup(std::unique_ptr<Pipe> pipe, const std::string& server) { stop(), pipe_ = std::move(pipe), server_ = server; }
    bool available() const { return pipe_ && !server_.empty(); }
    void stop();

    // El jugador
    void ask(double now, const std::string& key);
    void askAgain() { askedAt_ = -1; }         // lo que se sabía ya no vale
    Status status() const { return status_; }
    const std::string& list() const { return list_; }  // qué datos y protocolo tiene Port Dev (publicList)
    const std::string& devWho() const { return who_; }

    // Port Dev. serve en cada fotograma: list, los datos propios; on: se le puede llamar
    void serve(double now, bool on, const std::string& list, const std::string& key);
    bool serving() const { return serving_ && open_; }
    bool refused() const { return refused_; }  // el servidor no conoce esta clave
    const LiveReport* report() const { return has_ ? &report_ : nullptr; }
    bool heard() const { return heard_; }      // ya ha dicho si lo hay
    void done() { tell("done"); }              // ha acabado, o no se va
    void block() { tell("block"); }            // y que ese jugador no envíe más
    void unblock() { say("unblock"); }

    bool update(double now);                   // true: ha cambiado algo

private:
    void say(const std::string& s) { if (serving_ && open_) pipe_->send({s.begin(), s.end()}); }
    void tell(const char* what);

    std::unique_ptr<Pipe> pipe_;
    std::string server_, list_, who_;
    Status status_ = Status::kClosed;
    bool asking_ = false, serving_ = false, open_ = false, refused_ = false, has_ = false, heard_ = false;
    double askedAt_ = -1, retryAt_ = -1, wait_ = 2;
    std::string mine_;                         // la lista de Port Dev
    LiveReport report_;
};

}  // namespace f3net
