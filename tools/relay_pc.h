// La conexión con el servidor de salas (net/relay.h) en el PC, para probar: una de verdad (WinHTTP) y un servidor de mentira
// en memoria, con el retraso y los cortes que se quieran
#pragma once
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "net/relay.h"

std::unique_ptr<f3net::Pipe> makeWebPipe();  // relay_pc.cpp

// Lo mismo que hace servidor/salas.js, sin los límites de las listas. El tiempo lo pone la prueba
struct FakeRooms {
    double now = 0, delay = 0.05, jitter = 0.03;
    bool up = true;                 // hay servidor
    struct Client;
    struct Room { Client* host = nullptr; Client* guest = nullptr; };
    std::map<std::string, Room> rooms;
    std::string listOf(const std::string& list, const std::string& viewer) {
        std::string s;
        for (auto& [code, r] : rooms) {
            if (!r.host || r.guest || r.host->card.size() < 5 || r.host->card[0] != list || r.host->card[4] != "0") continue;
            s += (s.empty() ? "" : "\n") + code + "\t" + r.host->card[2] + "\t" + r.host->card[1] + "\t" + r.host->card[3];
            if (std::count(r.host->card.begin() + 5, r.host->card.end(), "+" + viewer)) s += "\t" + r.host->who;
        }
        return s;
    }
    size_t cards = 0, messages = 0, bytes = 0, biggest = 0;
    uint32_t dice = 1;
    double late() { return dice = dice * 1103515245u + 12345u, delay + jitter * double(dice >> 16 & 0x7FFF) / 32768; }

    struct Client : f3net::Pipe {
        FakeRooms& s;
        State st = State::kClosed;
        int code = 0;
        std::string room, key, who;
        std::vector<std::string> card;  // la de una baliza pública
        bool list = false;
        bool host = false;
        bool cable = true;          // false: a este le ha fallado la red
        double openAt = 0, last = 0;
        std::deque<std::pair<double, Message>> in;
        explicit Client(FakeRooms& r) : s(r) {}
        ~Client() override { close(); }
        Client*& seat() { return host ? s.rooms[room].host : s.rooms[room].guest; }
        Client*& other() { return host ? s.rooms[room].guest : s.rooms[room].host; }
        void give(Message m) { last = std::max(last, s.now + s.late()), in.push_back({last, std::move(m)}); }  // en orden, como TCP
        void word(const std::string& w) { give({true, {w.begin(), w.end()}}); }
        void out(int why) {         // fuera de la sala
            if (st == State::kOpen && !list && seat() == this) {
                seat() = nullptr;
                if (other()) other()->word("gone");
            }
            st = State::kClosed, code = why;
        }
        void open(const std::string& url, const std::string& role, const std::string& k) override {
            close();
            in.clear(), card.clear();
            list = url.find("/public/") != std::string::npos;
            room = url.substr(url.rfind('/') + 1), key = k.substr(0, 32), who = k.substr(32, 16), host = role == "host";
            st = State::kOpening, openAt = s.now + 3 * s.late(), last = 0, code = 0;
        }
        void close() override { out(0); }
        State state() override {
            if (st != State::kClosed && (!cable || !s.up)) out(0);
            if (st == State::kOpening && s.now >= openAt) {
                if (list) {
                    st = State::kOpen, word(s.listOf(room, who));
                    return st;
                }
                Client* there = seat();
                if (there && there->key != key) return out(409), st;
                if (!host && !other()) return out(404), st;
                if (!host && std::count(other()->card.begin(), other()->card.end(), who)) return out(409), st;
                if (there && there != this) there->st = State::kClosed, there->code = 0;
                st = State::kOpen;
                seat() = this;
                if (other()) other()->word("here " + who), word("here " + other()->who);
            }
            return st;
        }
        int why() override { return code; }
        bool send(const std::vector<uint8_t>& b) override {
            if (state() != State::kOpen) return false;
            if (b[0] == 3) {
                if (!host) return true;
                card.assign(1, "");
                for (size_t i = 1; i < b.size(); ++i) b[i] == '\n' ? card.push_back("") : card.back().push_back(char(b[i]));
                ++s.cards;
                if (Client* g = other(); g && std::count(card.begin(), card.end(), g->who)) g->out(0);
                return true;
            }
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
