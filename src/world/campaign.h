// La campaña entre todos: una partida con los personajes de quienes la juegan. Viven en la del anfitrión y se guardan con ella; cada
// uno elige el suyo al entrar, y allí sube de nivel. La suya propia ni se toca. Por la red, net/party.h; el viaje, friend_visit
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

struct Campaign {
    struct Member {
        uint32_t id = 0;
        std::string owner;           // de qué gafas es (Relay::friendWho): a ellas se les enseña el primero. Vacío: entró por la red local
        std::string name;
        int level = 1;
        std::vector<uint8_t> hero;   // GameWorld::onlineGame
    };
    static constexpr size_t kMost = 24;
    uint32_t id = 0;                 // 0: no es una campaña
    std::vector<Member> all;
    const Member* find(uint32_t who) const {
        for (const Member& m : all)
            if (m.id == who) return &m;
        return nullptr;
    }
};
// La de una partida guardada, o la del mundo recién llegado del anfitrión. id 0: no la hay
Campaign readCampaign(const std::vector<uint8_t>& save);

}  // namespace f3
