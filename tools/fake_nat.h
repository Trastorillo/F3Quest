// Internet de mentira para probar la conexión directa (net/direct.h): cada uno detrás de su router, y un STUN
#pragma once
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "net/direct.h"

struct FakeInternet {
    // Lo que hace el router con lo que llega y con los puertos que da
    enum Nat {
        kFull,        // deja pasar todo a un puerto que ya ha abierto alguien de dentro
        kNormal,      // solo desde quien se haya escrito antes, con su puerto (lo corriente en casa)
        kSymmetric,   // y además un puerto distinto para cada destino (operadoras, empresas)
        kClosed       // no deja salir UDP
    };
    double now = 0, delay = 0.03;
    uint32_t dice = 9;
    int loss = 0;               // de cada 100
    size_t sent = 0, plain = 0;  // plain: paquetes en los que se lee algo de lo que se dice
    size_t bobs = 0;             // "Bob" son tres letras: en megas de datos cifrados sale alguna vez por azar

    static f3net::Address at(const std::string& s) { f3net::Address a; f3net::Address::parse(s, a); return a; }
    struct Box;
    struct Fly { double at; f3net::Address from, to; std::vector<uint8_t> data; };
    std::vector<Fly> fly;
    std::vector<Box*> boxes;
    f3net::Address stun = at("9.9.9.9:3478");
    bool stunUp = true;

    struct Box : f3net::Datagrams {
        FakeInternet& net;
        Nat nat;
        f3net::Address in, out;     // dentro de casa, y la de fuera (el puerto lo da el router)
        bool cable = true, isOpen = false, asked = false;
        uint16_t next;
        std::map<std::pair<uint32_t, uint16_t>, uint16_t> ports;         // destino -> puerto de fuera
        std::map<uint16_t, std::set<std::pair<uint32_t, uint16_t>>> let; // puerto de fuera -> a quién se ha escrito
        std::vector<std::pair<f3net::Address, std::vector<uint8_t>>> inbox;
        Box(FakeInternet& n, Nat k, const std::string& home, const std::string& outside) : net(n), nat(k), in(at(home)), out(at(outside)), next(uint16_t(20000 + 1000 * n.boxes.size())) { n.boxes.push_back(this); }
        ~Box() override { net.boxes.erase(std::find(net.boxes.begin(), net.boxes.end(), this)); }
        bool open() override { return isOpen = true; }
        void close() override { isOpen = false, inbox.clear(), ports.clear(), let.clear(); }
        void newRouter(const std::string& outside) { out = at(outside), ports.clear(), let.clear(), next = uint16_t(next + 77); }
        std::vector<f3net::Address> mine() override { return {in}; }
        void lookUp(const std::string&) override { asked = true; }
        uint32_t found() override { return asked ? net.stun.ip : 0; }
        void send(const f3net::Address& to, const std::vector<uint8_t>& data) override {
            if (!isOpen || !cable || nat == kClosed) return;
            ++net.sent;
            auto has = [&](const std::string& s) { return std::search(data.begin(), data.end(), s.begin(), s.end()) != data.end(); };
            net.plain += has("Alice");
            if (has("Bob") && ++net.bobs > 1) ++net.plain;
            net.dice = net.dice * 1103515245u + 12345u;
            if (int(net.dice >> 16) % 100 < net.loss) return;
            const auto dest = std::make_pair(to.ip, to.port);
            uint16_t& port = ports[nat == kSymmetric ? dest : std::make_pair(0u, uint16_t(0))];
            if (!port) port = next++;
            let[port].insert(dest);
            net.fly.push_back({net.now + net.delay, {out.ip, port}, to, data});
        }
        bool receive(std::vector<uint8_t>& data, f3net::Address& from) override {
            net.deliver();
            if (inbox.empty() || !cable) return false;
            from = inbox.front().first, data = std::move(inbox.front().second);
            inbox.erase(inbox.begin());
            return true;
        }
    };

    void deliver() {
        for (size_t i = 0; i < fly.size();) {
            if (fly[i].at > now) { ++i; continue; }
            const Fly f = std::move(fly[i]);
            fly.erase(fly.begin() + long(i));
            if (f.to == stun) {
                if (!stunUp || f.data.size() != 20) continue;
                std::vector<uint8_t> r = f.data;
                r[0] = 1, r[1] = 1, r[3] = 12;
                const uint8_t* ip = reinterpret_cast<const uint8_t*>(&f.from.ip);
                const uint8_t cookie[4] = {0x21, 0x12, 0xA4, 0x42};
                for (const int b : {0, 0x20, 0, 8, 0, 1, (f.from.port >> 8) ^ 0x21, (f.from.port & 255) ^ 0x12}) r.push_back(uint8_t(b));
                for (int k = 0; k < 4; ++k) r.push_back(uint8_t(ip[k] ^ cookie[k]));
                fly.push_back({now + delay, stun, f.from, r});
                continue;
            }
            for (Box* b : boxes) {
                if (!b->isOpen || b->out.ip != f.to.ip) continue;
                const auto it = b->let.find(f.to.port);
                if (it == b->let.end() || (b->nat != kFull && !it->second.count({f.from.ip, f.from.port}))) continue;
                b->inbox.push_back({f.from, f.data});
            }
        }
    }
};
