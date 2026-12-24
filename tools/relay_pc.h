// La conexión con el servidor de salas (net/relay.h) en el PC, para probar: una de verdad (WinHTTP) y un servidor de mentira
// en memoria, con el retraso y los cortes que se quieran
#pragma once
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "net/relay.h"

std::unique_ptr<f3net::Pipe> makeWebPipe();  // relay_pc.cpp

// Lo mismo que hace servidor/salas.js. El tiempo lo pone la prueba
struct FakeRooms {
    double now = 0, delay = 0.05, jitter = 0.03;
    bool up = true;                 // hay servidor
    struct Client;
    struct Room { Client* host = nullptr; Client* guest = nullptr; };
    std::map<std::string, Room> rooms;
    size_t messages = 0, bytes = 0, biggest = 0;
    uint32_t dice = 1;
    double late() { return dice = dice * 1103515245u + 12345u, delay + jitter * double(dice >> 16 & 0x7FFF) / 32768; }

    struct Client : f3net::Pipe {
        FakeRooms& s;
        State st = State::kClosed;
        int code = 0;
        std::string room, key;
        bool host = false;
        bool cable = true;          // false: a este le ha fallado la red
        double openAt = 0, last = 0;
        std::deque<std::pair<double, Message>> in;
        explicit Client(FakeRooms& r) : s(r) {}
        ~Client() override { close(); }
        Client*& seat() { return host ? s.rooms[room].host : s.rooms[room].guest; }
        Client*& other() { return host ? s.rooms[room].guest : s.rooms[room].host; }
        void give(Message m) { last = std::max(last, s.now + s.late()), in.push_back({last, std::move(m)}); }  // en orden, como TCP
        void word(const char* w) { give({true, {w, w + std::char_traits<char>::length(w)}}); }
        void out(int why) {         // fuera de la sala
            if (st == State::kOpen && seat() == this) {
                seat() = nullptr;
                if (other()) other()->word("gone");
            }
            st = State::kClosed, code = why;
        }
        void open(const std::string& url, const std::string& role, const std::string& k) override {
            close();
            in.clear();
            room = url.substr(url.rfind('/') + 1), key = k, host = role == "host";
            st = State::kOpening, openAt = s.now + 3 * s.late(), last = 0, code = 0;
        }
        void close() override { out(0); }
        State state() override {
            if (st != State::kClosed && (!cable || !s.up)) out(0);
            if (st == State::kOpening && s.now >= openAt) {
                Client* there = seat();
                if (there && there->key != key) return out(409), st;
                if (!host && !other()) return out(404), st;
                if (there && there != this) there->st = State::kClosed, there->code = 0;
                st = State::kOpen;
                seat() = this;
                if (other()) other()->word("here"), word("here");
            }
            return st;
        }
        int why() override { return code; }
        bool send(const std::vector<uint8_t>& b) override {
            if (state() != State::kOpen) return false;
            ++s.messages, s.bytes += b.size(), s.biggest = std::max(s.biggest, b.size());
            if (other()) other()->give({false, b});
            return true;
        }
        bool receive(Message& m) override {
            if (state() != State::kOpen || in.empty() || in.front().first > s.now) return false;
            m = std::move(in.front().second);
            in.pop_front();
            return true;
        }
    };
};
