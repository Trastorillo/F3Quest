#include "world/pause_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {
constexpr int kEdge = 24;              // margen
constexpr int kTextX = 72;             // las líneas; delante queda sitio para la señal
constexpr int kHead = 62, kFoot = 50, kRow = 42;
constexpr int kPhotoW = 216, kPhotoH = 162;
const uint8_t kPaper[4] = {4, 18, 8, 255};  // sin transparencia: lo de detrás no estorba al leer


void fill(std::vector<uint8_t>& px, int x0, int y0, int x1, int y1, const uint8_t c[4]) {
    for (int y = std::max(0, y0); y < std::min(PauseView::kH, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(PauseView::kW, x1); ++x) std::memcpy(&px[size_t(y * PauseView::kW + x) * 4], c, 4);
}

// Mezcla sin tocar la opacidad del cuadro
void dot(std::vector<uint8_t>& px, int x, int y, const float rgb[3], float a) {
    if (x < 0 || y < 0 || x >= PauseView::kW || y >= PauseView::kH || a <= 0) return;
    uint8_t* p = &px[size_t(y * PauseView::kW + x) * 4];
    for (int k = 0; k < 3; ++k) p[k] = uint8_t(std::lround(float(p[k]) + (rgb[k] - float(p[k])) * std::min(1.0f, a)));
}

// La señal de wifi: un punto y tres arcos. x, y: el punto, abajo en el centro
void signal(std::vector<uint8_t>& px, float x, float y, const float rgb[3]) {
    for (int py = int(y) - 28; py <= int(y) + 5; ++py)
        for (int qx = int(x) - 24; qx <= int(x) + 24; ++qx) {
            const float dx = float(qx) - x, dy = y - float(py), r = std::sqrt(dx * dx + dy * dy);
            float a = 3.8f - r;  // el punto
            if (dy > std::fabs(dx) * 0.9f)
                for (const float ring : {10.0f, 17.5f, 25.0f}) a = std::max(a, 2.3f - std::fabs(r - ring));
            dot(px, qx, py, rgb, std::clamp(a, 0.0f, 1.0f));
        }
}

// "Hay más": una flecha
void arrow(std::vector<uint8_t>& px, int x, int y, bool up, const uint8_t c[4]) {
    for (int i = 0; i < 9; ++i) {
        const int half = up ? i : 8 - i;
        fill(px, x - half, y + i, x + half + 1, y + i + 1, c);
    }
}
}  // namespace

PauseView::PauseView(const GameData& data) : doc_(data, kW, kH, GameOptions::color(0), false) {}

void PauseView::text(std::vector<uint8_t>& out, int font, float x, float y, const std::string& s, const float rgb[3]) {
    doc_.setColor(rgb);
    doc_.drawText(out, font, x, y, s);
}

std::string PauseView::fit(int font, std::string s, float width) {
    if (doc_.textWidth(font, s) <= width) return s;
    while (!s.empty() && doc_.textWidth(font, s + "...") > width) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}

std::vector<std::string> PauseView::wrap(int font, const std::string& s, float width) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= s.size();) {
        const size_t e = std::min(s.find('\n', a), s.size());
        std::string line;
        for (size_t i = a; i < e;) {
            const size_t sp = std::min(s.find(' ', i), e);
            const std::string word = s.substr(i, sp - i);
            if (!line.empty() && doc_.textWidth(font, line + " " + word) > width) out.push_back(line), line = word;
            else line += (line.empty() ? "" : " ") + word;
            i = sp + 1;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
        a = e + 1;
    }
    return out;
}

int PauseView::render(const MenuScreen& m, const float rgb[3], std::vector<uint8_t>& out) {
    out.resize(size_t(kW) * size_t(kH) * 4);
    fill(out, 0, 0, kW, kH, kPaper);
    // Algo más clara que el color elegido: es lo que hace que se lea de lejos
    float ink[3], soft[3], dark[3];
    for (int k = 0; k < 3; ++k) {
        ink[k] = std::clamp(rgb[k] + (255 - rgb[k]) * 0.18f, 0.0f, 255.0f);
        soft[k] = ink[k] * 0.55f;
        dark[k] = kPaper[k];
    }
    const uint8_t bar[4] = {uint8_t(ink[0]), uint8_t(ink[1]), uint8_t(ink[2]), 255};
    fill(out, 0, 0, kW, 4, bar), fill(out, 0, kH - 4, kW, kH, bar), fill(out, 0, 0, 4, kH, bar), fill(out, kW - 4, 0, kW, kH, bar);
    text(out, kFont, kEdge, 28, fit(kFont, utf8ToGameText(m.title), kW - 2 * kEdge), ink);
    fill(out, kEdge, kHead - 4, kW - kEdge, kHead - 2, bar);
    fill(out, kEdge, kH - kFoot, kW - kEdge, kH - kFoot + 2, bar);
    const std::string foot = fit(kSmall, utf8ToGameText(m.footer), kW - 2 * kEdge);
    text(out, kSmall, kEdge, float(kH - kFoot + 20), foot, ink);
    hits_ = {};
    hits_.footer(foot, float(kH - kFoot + 4) / kH, float(kH - 4) / kH, [&](size_t i) { return (kEdge + doc_.textWidth(kSmall, foot.substr(0, i))) / kW; });

    // Lo elegido, debajo de la lista
    const bool photo = m.picture && m.picture->width > 0 && m.picture->rgba.size() == size_t(m.picture->width) * size_t(m.picture->height) * 4;
    const int infoX = photo ? kEdge + kPhotoW + 20 : kEdge;
    std::vector<std::string> info;
    for (const std::string& t : m.info)
        for (std::string& l : wrap(kFont, utf8ToGameText(t), float(kW - kEdge - infoX))) info.push_back(std::move(l));
    if (info.size() > 4) info.resize(4), info.back() = fit(kFont, info.back() + "   ...", float(kW - kEdge - infoX));
    const int infoH = photo ? kPhotoH + 16 : info.empty() ? 0 : int(info.size()) * kRow + 12;
    const int infoY = kH - kFoot - infoH, rows = std::max(1, (infoY - kHead - 4) / kRow), n = int(m.lines.size());
    if (infoH) {
        fill(out, kEdge, infoY + 2, kW - kEdge, infoY + 4, bar);
        for (size_t i = 0; i < info.size(); ++i) text(out, kFont, float(infoX), float(infoY + 25 + int(i) * (photo ? 40 : kRow)), info[i], ink);
    }
    if (photo) {  // en el color del menú, como todo lo demás
        const Image& p = *m.picture;
        for (int y = 0; y < kPhotoH; ++y)
            for (int x = 0; x < kPhotoW; ++x) {
                const uint8_t* c = &p.rgba[(size_t(y * p.height / kPhotoH) * size_t(p.width) + size_t(x * p.width / kPhotoW)) * 4];
                dot(out, kEdge + x, infoY + 10 + y, ink, float(c[0] * 77 + c[1] * 150 + c[2] * 29) / 65280);
            }
    }

    int first = n > rows ? std::clamp(m.selected - rows + 2, 0, n - rows) : 0;
    if (n > rows && m.selected < first) first = std::max(0, m.selected);
    if (m.pointing) first = kept_.place(m.title + std::to_string(n), m.selected, rows, n, m.scroll, first);
    else kept_.of.clear();
    if (n > rows) hits_.step = float(kRow) / kH;
    const int last = std::min(n, first + rows);
    for (int i = first; i < last; ++i) {
        const MenuLine& l = m.lines[size_t(i)];
        const int top = kHead + 2 + (i - first) * kRow;
        const bool sel = i == m.selected;
        if (sel) fill(out, kEdge - 8, top, kW - kEdge - 10, top + kRow - 2, bar);
        const float* c = sel ? dark : l.dim ? soft : ink;
        const std::string value = utf8ToGameText(l.value);
        const float right = float(kW - kEdge - 24), valueW = value.empty() ? 0 : doc_.textWidth(kFont, value) + 24, x = float(kTextX + l.indent * 16);
        if (l.icon == MenuLine::kOnline) signal(out, 42, float(top + 33), c);
        if (l.mark) text(out, kFont, 34, float(top + 15), "*", c);
        text(out, kFont, x, float(top + 15), fit(kFont, utf8ToGameText(l.text), right - valueW - x), c);
        if (!value.empty()) text(out, kFont, right - valueW + 24, float(top + 15), value, c);
        if (!l.selectable) continue;
        const float y0 = float(top) / kH, y1 = float(top + kRow) / kH;
        hits_.add(float(kEdge - 8) / kW, y0, float(kW - kEdge - 10) / kW, y1, MenuHit::kRow, i);
        if (value.size() > 2 && value.front() == '<' && value.back() == '>') {
            const float mid = right - (valueW - 24) / 2;
            hits_.add((right - valueW - 10) / kW, y0, mid / kW, y1, MenuHit::kLess, i);
            hits_.add(mid / kW, y0, float(kW - kEdge - 10) / kW, y1, MenuHit::kMore, i);
        }
    }
    if (first > 0) arrow(out, kW - kEdge, kHead + 8, true, bar);
    if (last < n) arrow(out, kW - kEdge, infoY - 14, false, bar);
    return last - first;
}

}  // namespace f3
