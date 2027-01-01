// La pantalla de novedades del menú inicial. Sale una vez por versión: al cerrarla se guarda kNews en los ajustes. Para la
// siguiente se cambian los textos y se sube kNews; si no se toca, no vuelve a salir.
#pragma once
#include <ctime>

namespace f3 {
constexpr int kNews = 380;
constexpr const char* kNewsTitle = "What's new in F3Quest 3.8";
struct NewsItem { const char *what, *more; };
constexpr NewsItem kNewsItems[] = {
    {"Shadows in the distance", "Buildings now cast their shadows from far away, not only when you get close."},
    {"A smoother flight", "What is ahead of your Vertibird loads first, and appears little by little."},
    {"Gentler weather", "Light and fog change slowly when you fly from one region to another."},
    {"A cooler headset", "If it gets too warm, the picture drops a step in resolution until it cools down."},
};
constexpr const char* kNewsHow = "Where to find a Vertibird";
constexpr const char* kNewsSteps[] = {
    "Nearest: Super-Duper Mart.",
    "Also Fort Independence, Rivet City, Tenpenny Tower...",
    "Or turn it on in Settings > Flight.",
};
constexpr const char* kNewsGreeting = "Happy New Year, Wastelander!";
constexpr const char* kNewsWish = "Thank you for playing. On January 1st, it snows in the Wasteland.";
// La felicitación, solo en diciembre y enero, y a quien no la leyera ya en la 3.6
constexpr int kNewsGreeted = 352;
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
