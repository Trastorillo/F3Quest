// La pantalla de novedades del menú inicial. Sale una vez por versión: al cerrarla se guarda kNews en los ajustes. Para la
// siguiente se cambian los textos y se sube kNews; si no se toca, no vuelve a salir.
#pragma once
#include <ctime>

namespace f3 {
constexpr int kNews = 352;
constexpr const char* kNewsTitle = "What's new in F3Quest 3.5.2";
struct NewsItem { const char *what, *more; };
constexpr NewsItem kNewsItems[] = {
    {"Fly a Vertibird", "Take off, cross the Wasteland and land where you like. Two friends can ride with you."},
    {"World radio", "Real stations from every country. In your Pip-Boy: Data > Radio > World Radio. In the Vertibird: the screen between the seats."},
    {"It stays where you park it", "Your saved game remembers it."},
    {"Better views from the air", "Rivers now reach the horizon."},
};
constexpr const char* kNewsHow = "How to get your Vertibird";
constexpr const char* kNewsSteps[] = {
    "1. Open Settings > Flight.",
    "2. Set Vertibird (test) to On.",
    "3. Go outdoors: it waits nearby.",
    "4. Walk up and choose Fly Vertibird.",
};
constexpr const char* kNewsGreeting = "Happy New Year, Wastelander!";
constexpr const char* kNewsWish = "Thank you for playing. On January 1st, it snows in the Wasteland.";
// La felicitación, solo en diciembre y enero: quien instale esta versión en verano no la ve
inline bool newsGreets(const std::tm& day) { return day.tm_mon == 11 || day.tm_mon == 0; }
inline bool newsGreets(std::time_t now) {
    std::tm day{};
#ifdef _WIN32
    localtime_s(&day, &now);
#else
    localtime_r(&now, &day);
#endif
    return newsGreets(day);
}
}  // namespace f3
