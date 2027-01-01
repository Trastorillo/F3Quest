// Las balizas públicas que hay ahora (servidor/salas.js): se piden, llegan de una vez y se cierra la conexión. Cada una trae el
// código de su sala, y desde ahí es como escribirlo (relay.h). Todo en el hilo que llama a update(), y nada espera.
#pragma once
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "net/relay.h"

namespace f3net {

struct PublicBeacon {
    std::string code, name, place, contact;  // solo si el anfitrión nos ha guardado
    int level = 1;
    bool third = false;  // ya tiene a alguien, y cabe otro
    int taken = 1, size = 2;  // cuántos hay, y para cuántos es
    bool campaign = false;
};

// Solo se ven las de quien puede jugar con uno: mismos datos (Hello::data) y mismo protocolo
std::string publicList(uint32_t data);

class PublicList {
public:
    static constexpr double kPatience = 12;  // s
    static constexpr size_t kMost = 60;
    enum class State { kIdle, kLooking, kReady, kFailed };

    void setup(std::unique_ptr<Pipe> pipe, const std::string& server) { stop(), pipe_ = std::move(pipe), server_ = server; }
    bool available() const { return pipe_ && !server_.empty(); }
    void look(const std::string& list, const std::string& key);
    void stop();
    // Ordenar la lista que se usa también al responder: el índice siempre identifica la misma sala.
    template<class Saved> void friendsFirst(Saved saved) {
        std::stable_partition(all_.begin(), all_.end(), [&](const PublicBeacon& b) {
            return !b.contact.empty() && saved(b.contact);
        });
    }
    void forget(const std::string& code);  // la propia no se enseña
    bool update(double now);   // true: ha cambiado
    State state() const { return state_; }
    const std::vector<PublicBeacon>& all() const { return all_; }

private:
    std::unique_ptr<Pipe> pipe_;
    std::string server_;
    State state_ = State::kIdle;
    double since_ = -1;
    std::vector<PublicBeacon> all_;
};

}  // namespace f3net
