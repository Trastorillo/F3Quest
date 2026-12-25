// Una partida guardada tal como se enseña en Load del menú de inicio (lb_saveload_template)
#pragma once
#include <cstdio>
#include <ctime>
#include <string>

#include "world/menu_tiles.h"
#include "world/savegame.h"

namespace f3 {

inline StartMenuView::State::Save titleSave(const std::string& name, const SaveHeader& h, const std::string& player = {}) {
    static const char* const kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    StartMenuView::State::Save s;
    // Como en el original: el número de la partida, o AUTO
    if (name.rfind("auto", 0) == 0) s.prefix = "AUTO";
    else if (const size_t d = name.find_first_of("0123456789"); d != std::string::npos) s.prefix = name.substr(d);
    s.place = h.place;
    s.player = player;
    char b[64];
    const std::time_t t = std::time_t(h.when);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    std::snprintf(b, sizeof b, "%d %s %d, %02d:%02d", tm.tm_mday, kMonths[tm.tm_mon % 12], tm.tm_year + 1900, tm.tm_hour, tm.tm_min);
    s.when = b;
    std::snprintf(b, sizeof b, "Level %d", h.level);
    s.level = b;
    const unsigned long long sec = h.played > 0 ? (unsigned long long)h.played : 0;
    std::snprintf(b, sizeof b, "%02llu:%02llu:%02llu", sec / 3600, sec / 60 % 60, sec % 60);
    s.played = b;
    return s;
}

}  // namespace f3
