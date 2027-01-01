#include "net/public_list.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "net/protocol.h"

namespace f3net {

std::string publicList(uint32_t data) {
    char s[24];
    std::snprintf(s, sizeof s, "%08x-%u", unsigned(data), unsigned(kProtocol));
    return s;
}

void PublicList::look(const std::string& list, const std::string& key) {
    if (!available() || state_ == State::kLooking) return;
    all_.clear();
    state_ = State::kLooking, since_ = -1;
    pipe_->open(server_ + "/public/" + list + "/4", "guest", key);
}

void PublicList::stop() {
    if (state_ == State::kLooking) pipe_->close();
    state_ = State::kIdle;
    all_.clear();
}

void PublicList::forget(const std::string& code) {
    all_.erase(std::remove_if(all_.begin(), all_.end(), [&](const PublicBeacon& b) { return b.code == code; }), all_.end());
}

bool PublicList::update(double now) {
    if (state_ != State::kLooking) return false;
    if (since_ < 0) since_ = now;
    // El servidor cierra en cuanto la envía: primero el estado, luego lo que haya llegado
    const Pipe::State s = pipe_->state();
    Pipe::Message m;
    while (pipe_->receive(m)) {
        if (!m.text) continue;
        std::istringstream lines(std::string(m.bytes.begin(), m.bytes.end()));
        for (std::string line; all_.size() < kMost && std::getline(lines, line);) {
            std::istringstream fields(line);
            std::string code, level, name, place;
            std::getline(fields, code, '\t'), std::getline(fields, level, '\t'), std::getline(fields, name, '\t'), std::getline(fields, place, '\t');
            PublicBeacon b;
            std::getline(fields, b.contact, '\t');
            std::string third;
            std::getline(fields, third, '\t');
            b.third = third == "third";
            std::string taken, size, mode;
            std::getline(fields, taken, '\t'), std::getline(fields, size, '\t'), std::getline(fields, mode, '\t');
            b.size = std::clamp(std::atoi(size.c_str()), 2, 1 + kGuests), b.taken = std::clamp(std::atoi(taken.c_str()), 1, b.size);
            b.campaign = mode == "campaign";
            if (b.contact.size() != 16 || b.contact.find_first_not_of("0123456789abcdef") != std::string::npos) b.contact.clear();
            b.code = cleanCode(code), b.name = cleanName(name), b.place = cleanName(place);
            b.level = std::clamp(std::atoi(level.c_str()), 1, 99);
            if (!b.code.empty() && !b.name.empty()) all_.push_back(std::move(b));
        }
        pipe_->close();
        state_ = State::kReady;
        return true;
    }
    if (s != Pipe::State::kClosed && now - since_ < kPatience) return false;
    pipe_->close();
    state_ = State::kFailed;
    return true;
}

}  // namespace f3net
