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
    struct Room { Client *host = nullptr, *guest = nullptr, *host3 = nullptr, *guest3 = nullptr; };  // y la segunda plaza
    std::map<std::string, Room> rooms;
    std::string listOf(const std::string& list, const std::string& viewer, bool thirds = false) {
        std::string s;
        for (auto& [code, r] : rooms) {
            const bool third = thirds && r.guest && r.host3 && !r.guest3;
            if (!r.host || (r.guest && !third) || r.host->card.size() < 5 || r.host->card[0] != list || r.host->card[4] != "0") continue;
            s += (s.empty() ? "" : "\n") + code + "\t" + r.host->card[2] + "\t" + r.host->card[1] + "\t" + r.host->card[3];
            if (std::count(r.host->card.begin() + 5, r.host->card.end(), "+" + viewer)) s += "\t" + r.host->who;
            else if (third) s += "\t";
            if (third) s += "\tthird";
        }
        return s;
    }
    // Live Report: la clave de Port Dev, quién lo es y está, y el sitio
    std::string devKey, devList;
    Client* devAt = nullptr;
    std::string slot;               // el código de la sala que lo tiene
    std::string slotCard;
    void free(const std::string& why);
    size_t cards = 0, messages = 0, bytes = 0, biggest = 0;
    uint32_t dice = 1;
    double late() { return dice = dice * 1103515245u + 12345u, delay + jitter * double(dice >> 16 & 0x7FFF) / 32768; }

    struct Client : f3net::Pipe {
        FakeRooms& s;
        State st = State::kClosed;
        int code = 0;
        std::string room, key, who;
        std::vector<std::string> card;  // la de una baliza pública
        bool list = false, desk = false, dev = false, reporting = false;
        bool host = false, third = false;
        bool cable = true;          // false: a este le ha fallado la red
        double openAt = 0, last = 0;
        std::deque<std::pair<double, Message>> in;
        explicit Client(FakeRooms& r) : s(r) {}
        ~Client() override { close(); }
        Client*& seat() { return third ? host ? s.rooms[room].host3 : s.rooms[room].guest3 : host ? s.rooms[room].host : s.rooms[room].guest; }
        Client*& other() { return third ? host ? s.rooms[room].guest3 : s.rooms[room].host3 : host ? s.rooms[room].guest : s.rooms[room].host; }
        void give(Message m) { last = std::max(last, s.now + s.late()), in.push_back({last, std::move(m)}); }  // en orden, como TCP
        void word(const std::string& w) { give({true, {w.begin(), w.end()}}); }
        void out(int why) {         // fuera de la sala
            if (st == State::kOpen && desk && s.devAt == this) s.devAt = nullptr, s.free("off");
            if (st == State::kOpen && reporting && s.slot == room) reporting = false, s.free("");
            if (st == State::kOpen && !list && !desk && seat() == this) {
                seat() = nullptr;
                if (other()) other()->word("gone");
                if (Client* t = s.rooms[room].host3; host && !third && t) t->out(4000);
            }
            st = State::kClosed, code = why;
        }
        void open(const std::string& at, const std::string& role, const std::string& k) override {
            close();
            in.clear(), card.clear();
            auto ends = [&](const std::string& e) { return at.size() > e.size() && at.compare(at.size() - e.size(), e.size(), e) == 0; };
            list = at.find("/public/") != std::string::npos, third = ends("/third") || (list && ends("/3"));
            const std::string url = third ? at.substr(0, at.rfind('/')) : at;
            list = url.find("/public/") != std::string::npos;
            room = url.substr(url.rfind('/') + 1), key = k.substr(0, 32), who = k.substr(32, 16), host = role == "host";
            desk = url.size() > 4 && url.compare(url.size() - 4, 4, "/dev") == 0, reporting = false;
            dev = k.size() == 128 && k.substr(64) == s.devKey;
            st = State::kOpening, openAt = s.now + 3 * s.late(), last = 0, code = 0;
        }
        void close() override { out(0); }
        State state() override {
            if (st != State::kClosed && (!cable || !s.up)) out(0);
            if (st == State::kOpening && s.now >= openAt) {
                if (list) {
                    st = State::kOpen, word(s.listOf(room, who, third));
                    return st;
                }
                if (desk) {
                    if (host && !dev) return out(403), st;
                    st = State::kOpen;
                    if (host) s.devAt = this;
                    else word(!s.devAt || s.devList.empty() ? "closed" : !s.slot.empty() ? "busy" : "open\t" + s.devList + "\t" + s.devAt->who);
                    return st;
                }
                Client* there = seat();
                if (third) {
                    const Room& r = s.rooms[room];
                    if (!r.host || (!host && (r.host->reporting || !r.host3))) return out(404), st;
                    if (host && r.host->key != key) return out(403), st;
                    if (!host && ((r.guest && r.guest->who == who) || std::count(r.host->card.begin(), r.host->card.end(), who))) return out(409), st;
                }
                if (!host && other() && other()->reporting && !dev) return out(404), st;
                if (there && there->key != key) return out(409), st;
                if (!host && !other()) return out(404), st;
                if (!host && std::count(other()->card.begin(), other()->card.end(), who)) return out(409), st;
                if (there && there != this) there->st = State::kClosed, there->code = 0;
                st = State::kOpen;
                seat() = this;
                if (other()) other()->word("here " + who + (dev ? " dev" : "")), word("here " + other()->who + (other()->dev ? " dev" : ""));
            }
            return st;
        }
        int why() override { return code; }
        bool send(const std::vector<uint8_t>& b) override {
            if (state() != State::kOpen) return false;
            if (desk) {
                const std::string t(b.begin(), b.end());
                if (t.compare(0, 3, "on\n") == 0) s.devList = t.substr(3), word(s.slot.empty() ? "report" : s.slotCard);
                if (t == "off") s.free("off"), s.devList.clear();
                if (t == "done\n" + s.slot || t == "block\n" + s.slot) s.free("no");
                return true;
            }
            if (b[0] == 4) {
                if (b.size() == 1) return reporting = false, s.slot == room ? s.free("") : void(), true;
                std::vector<std::string> f(1);
                for (size_t i = 1; i < b.size(); ++i) b[i] == '\n' ? f.push_back("") : f.back().push_back(char(b[i]));
                if (s.slot == room) return true;
                if (!s.devAt || s.devList.empty()) return word("report closed"), true;
                if (!s.slot.empty()) return word("report busy"), true;
                if (f[0] != s.devList) return word("report other"), true;
                reporting = true, s.slot = room, s.slotCard = "report\t" + room + "\t" + who + "\t" + f[2] + "\t" + f[1] + "\t" + f[3] + "\t" + f[4] + "\t" + f[5] + "\t" + f[6] + "\t" + f[7] + "\t" + f[8];
                word("report ok"), s.devAt->word(s.slotCard);
                return true;
            }
            if (b[0] == 3) {
                if (!host || third) return true;
                card.assign(1, "");
                for (size_t i = 1; i < b.size(); ++i) b[i] == '\n' ? card.push_back("") : card.back().push_back(char(b[i]));
                ++s.cards;
                if (Client* g = other(); g && std::count(card.begin(), card.end(), g->who)) g->out(0);
                if (Client* g = s.rooms[room].guest3; g && std::count(card.begin(), card.end(), g->who)) g->out(0);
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

inline void FakeRooms::free(const std::string& why) {
    if (slot.empty()) return;
    Client* h = rooms[slot].host;
    slot.clear();
    if (h && h->reporting) h->reporting = false, h->word("report " + why);
    if (devAt) devAt->word("report");
}
