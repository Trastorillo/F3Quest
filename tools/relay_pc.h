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
    struct Room { Client *hosts[3] = {}, *guests[3] = {}; Client*& host = hosts[0]; Client*& guest = guests[0]; Room() = default; };  // la primera plaza y las de más
    std::map<std::string, Room> rooms;
    // seats: la lista de las versiones que saben de tantos jugadores (2, 3 o 4)
    std::string listOf(const std::string& list, const std::string& viewer, int seats = 2) {
        std::string s;
        for (auto& [code, r] : rooms) {
            const bool campaign = r.host && std::count(r.host->card.begin(), r.host->card.end(), "*campaign");
            const auto room = [&](int i) { return seats > i + 1 && r.guest && r.hosts[i] && !r.guests[i]; };
            const bool third = room(1) || room(2);
            if (!r.host || (r.guest && !third) || r.host->card.size() < 5 || r.host->card[0] != list || r.host->card[4] != "0") continue;
            const bool knows = std::count(r.host->card.begin() + 5, r.host->card.end(), "+" + viewer) > 0;
            if (campaign && (seats < 4 || !knows)) continue;
            s += (s.empty() ? "" : "\n") + code + "\t" + r.host->card[2] + "\t" + r.host->card[1] + "\t" + r.host->card[3];
            if (seats == 4) {
                int taken = 1, size = 1;
                for (int i = 0; i < 3; ++i) taken += r.guests[i] != nullptr, size += r.hosts[i] != nullptr;
                s += "\t" + (knows ? r.host->who : "") + "\t" + (third ? "third" : "") + "\t" + std::to_string(taken) + "\t" + std::to_string(size) + "\t" + (campaign ? "campaign" : "");
                continue;
            }
            if (knows) s += "\t" + r.host->who;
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
        bool host = false;
        int place = 0;              // cuál de las plazas. En una lista, de qué versiones es
        bool cable = true;          // false: a este le ha fallado la red
        double openAt = 0, last = 0;
        std::deque<std::pair<double, Message>> in;
        explicit Client(FakeRooms& r) : s(r) {}
        ~Client() override { close(); }
        Client*& seat() { return (host ? s.rooms[room].hosts : s.rooms[room].guests)[place]; }
        Client*& other() { return (host ? s.rooms[room].guests : s.rooms[room].hosts)[place]; }
        void give(Message m) { last = std::max(last, s.now + s.late()), in.push_back({last, std::move(m)}); }  // en orden, como TCP
        void word(const std::string& w) { give({true, {w.begin(), w.end()}}); }
        void out(int why) {         // fuera de la sala
            if (st == State::kOpen && desk && s.devAt == this) s.devAt = nullptr, s.free("off");
            if (st == State::kOpen && reporting && s.slot == room) reporting = false, s.free("");
            if (st == State::kOpen && !list && !desk && seat() == this) {
                seat() = nullptr;
                if (other()) other()->word("gone");
                for (int i = 1; i < 3 && host && !place; ++i) if (Client* t = s.rooms[room].hosts[i]) t->out(4000);
            }
            st = State::kClosed, code = why;
        }
        void open(const std::string& at, const std::string& role, const std::string& k) override {
            close();
            in.clear(), card.clear();
            auto ends = [&](const std::string& e) { return at.size() > e.size() && at.compare(at.size() - e.size(), e.size(), e) == 0; };
            list = at.find("/public/") != std::string::npos, place = ends("/third") || (list && ends("/3")) ? 1 : ends("/fourth") || (list && ends("/4")) ? 2 : 0;
            const std::string url = place ? at.substr(0, at.rfind('/')) : at;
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
                    st = State::kOpen, word(s.listOf(room, who, 2 + place));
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
                if (place) {
                    const Room& r = s.rooms[room];
                    if (!r.host || (!host && (r.host->reporting || !r.hosts[place]))) return out(404), st;
                    if (host && r.host->key != key) return out(403), st;
                    bool twice = false;
                    for (int i = 0; i < 3; ++i) twice |= i != place && r.guests[i] && r.guests[i]->who == who;
                    if (!host && (twice || std::count(r.host->card.begin(), r.host->card.end(), who))) return out(409), st;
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
                if (!host || place) return true;
                card.assign(1, "");
                for (size_t i = 1; i < b.size(); ++i) b[i] == '\n' ? card.push_back("") : card.back().push_back(char(b[i]));
                ++s.cards;
                for (Client* g : std::vector<Client*>(s.rooms[room].guests, s.rooms[room].guests + 3))
                    if (g && std::count(card.begin(), card.end(), g->who)) g->out(0);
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
