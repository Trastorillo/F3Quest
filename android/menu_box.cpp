#include "menu_box.h"

#include <algorithm>

namespace menubox {
namespace {

const uint8_t kPaper[4] = {6, 28, 12, 235};
const uint8_t kInk[4] = {60, 255, 120, 255};
const uint8_t kTitle[4] = {255, 220, 120, 255};
const uint8_t kWhite[4] = {235, 235, 235, 255};

constexpr int kLine = 20, kGap = 10;       // alto de línea y separación entre opciones
constexpr int kTop = 14, kFoot = 34;       // márgenes: arriba, y abajo con la ayuda
constexpr int kTextCols = kW / 12 - 3;
constexpr int kButtonCols = (kW - 20 - 30) / 12;  // a la derecha queda sitio para las flechas

// Flecha de "hay más", con la punta arriba o abajo
void arrow(vrtext::Canvas& c, int x, int y, bool up) {
    for (int i = 0; i < 7; ++i) {
        const int half = up ? i : 6 - i;
        c.fill(x - half, y + i, x + half + 1, y + i + 1, kInk);
    }
}

// La copa de los trofeos (figuras de origami), centrada en x
constexpr int kCupDot = 8, kCupRows = 14;
void cup(vrtext::Canvas& c, int x, int y) {
    static const char* const k[kCupRows] = {"..#########..", "###########.#", "#.#########.#", "#.#########.#", "#.#########.#", ".##########.#", "..#########..",
                                            "...#######...", "....#####....", ".....###.....", ".....###.....", "....#####....", "...#######...", "...#######..."};
    for (int r = 0; r < kCupRows; ++r)
        for (int i = 0; i < 13; ++i) {
            // Simétrica: se dibuja la mitad izquierda y su reflejo
            if (k[r][i < 7 ? i : 12 - i] != '#') continue;
            const int px = x + (i * 2 - 13) * kCupDot / 2, py = y + r * kCupDot;
            c.fill(px, py, px + kCupDot, py + kCupDot, i == 4 && r > 0 && r < 7 ? kWhite : kTitle);
        }
}

}  // namespace

void draw(vrtext::Canvas& c, const std::string& title, const std::string& text,
          const std::vector<std::string>& buttons, State& s) {
    c.resize(kW, kH);
    s.hits = {};
    using Hit = f3::MenuHit;
    const std::vector<std::string> head = vrtext::wrap(vrtext::plain(title), kTextCols);
    const std::vector<std::string> body = vrtext::wrap(vrtext::plain(text), kTextCols);
    std::vector<std::vector<std::string>> opts;
    std::vector<int> at;  // y de cada opción dentro de la lista
    int listH = 0;
    for (const std::string& b : buttons) {
        opts.push_back(vrtext::wrap(vrtext::plain(b), kButtonCols));
        if (opts.back().empty()) opts.back().push_back("");
        at.push_back(listH);
        listH += int(opts.back().size()) * kLine + kGap;
    }

    // Reparto del alto. Si no cabe todo, el texto cede hasta quedarse con un tercio y las opciones se desplazan
    const int headH = head.empty() ? 0 : int(head.size()) * kLine + 6;
    const int room = kH - kTop - kFoot - headH - kGap;
    int bodyH = int(body.size()) * kLine;
    if (bodyH + listH > room) bodyH = std::min(bodyH, std::max(room - listH, room / 3));
    const int bodyLines = bodyH / kLine;
    bodyH = bodyLines * kLine;
    const int viewH = std::min(listH, room - bodyH);
    const int h = std::clamp(kTop + headH + bodyH + kGap + viewH + kFoot, kMinH, kH);
    const int y0 = (kH - h) / 2, y1 = y0 + h;

    c.fill(0, y0, kW, y1, kPaper);
    c.fill(0, y0, kW, y0 + 3, kInk);
    c.fill(0, y1 - 3, kW, y1, kInk);
    int y = y0 + kTop;
    for (const std::string& l : head) {
        c.text(14, y, l, kTitle);
        y += kLine;
    }
    if (!head.empty()) y += 6;

    s.pages = bodyLines > 0 ? std::max(1, (int(body.size()) + bodyLines - 1) / bodyLines) : 1;
    s.page = std::clamp(s.page, 0, s.pages - 1);
    for (int i = 0; i < bodyLines && s.page * bodyLines + i < int(body.size()); ++i)
        c.text(14, y + i * kLine, body[size_t(s.page * bodyLines + i)], kWhite);

    // Opciones: se ven enteras las que caben desde first; la elegida, siempre
    const int n = int(opts.size()), top = y1 - kFoot - viewH, bottom = top + viewH;
    if (const int free = top - y - bodyH; title.rfind("Trophy: ", 0) == 0 && free >= kCupRows * kCupDot + 10) cup(c, kW / 2, y + bodyH + (free - kCupRows * kCupDot) / 2);
    if (n > 0) {
        s.selected = std::clamp(s.selected, 0, n - 1);
        s.first = std::clamp(s.first, 0, s.selected);
        auto endOf = [&](int i) { return at[size_t(i)] + int(opts[size_t(i)].size()) * kLine + kGap; };
        while (s.first < s.selected && endOf(s.selected) - at[size_t(s.first)] > viewH) ++s.first;
        while (s.first > 0 && listH - at[size_t(s.first - 1)] <= viewH) --s.first;  // sin hueco al final
        int last = s.first;
        for (int i = s.first; i < n; ++i) {
            if (i > s.first && endOf(i) - at[size_t(s.first)] > viewH) break;
            last = i;
            const bool sel = i == s.selected;
            int oy = top + at[size_t(i)] - at[size_t(s.first)] + kGap / 2;
            s.hits.add(8.0f / kW, float(oy - 5) / kH, float(kW - 8) / kW, float(std::min(bottom, oy + int(opts[size_t(i)].size()) * kLine + 5)) / kH, Hit::kRow, i);
            if (sel) c.fill(8, oy - 5, kW - 8, std::min(bottom, oy + int(opts[size_t(i)].size()) * kLine + 1), kInk);
            for (const std::string& l : opts[size_t(i)]) {
                if (oy + 14 > bottom) break;
                c.text(20, oy, l, sel ? kPaper : kInk);
                oy += kLine;
            }
        }
        if (s.first > 0) arrow(c, kW / 2, top - 8, true);
        if (last + 1 < n) arrow(c, kW / 2, bottom + 1, false);
        if (s.first > 0 || last + 1 < n) s.hits.step = float(kLine + kGap) / kH;
    }
    std::string help = "STICK: SELECT   A OR TRIGGER: ACCEPT";
    if (s.pages > 1) {  // las flechas de la página, y el texto entero para la siguiente
        const float x = float(14 + 12 * int(help.size() + 3)), w = 12 * 7, top1 = float(y1 - 34) / kH, end = float(y1) / kH;
        s.hits.add(x / kW, top1, (x + w / 2) / kW, end, Hit::kPage, -1), s.hits.add((x + w / 2) / kW, top1, (x + w + 12) / kW, end, Hit::kPage, 1);
        s.hits.add(0, float(y) / kH, 1, float(y + bodyH) / kH, Hit::kPage, s.page + 1 < s.pages ? 1 : -1);
    }
    if (s.pages > 1) help += "   < " + std::to_string(s.page + 1) + "/" + std::to_string(s.pages) + " >";
    c.text(14, y1 - 22, help, kInk);
}

}  // namespace menubox
