#include "log.h"
#include "pipboy.h"

#include "hand_input.h"
#include "stereo.h"
#include "vr_text.h"

#include "data/dds.h"
#include "world/char_menus.h"
#include "world/character.h"
#include "world/pause_view.h"
#include "world/pipboy_view.h"


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {

constexpr int kTexW = 384, kTexH = 256;  // panel de 32×16 caracteres (5×7 a escala 2, celda 12×16)
constexpr int kScale = 2, kCellW = 12, kCellH = 16;
constexpr int kCols = kTexW / kCellW;
// El cuadro mide 1,5 × 1 (como la textura); su tamaño real lo da la colocación (PipBoy::offset)
constexpr float kAspect = float(kTexW) / float(kTexH);
constexpr float kGrabReach = 0.15f;  // metros: la mano derecha tiene que estar así de cerca del centro para agarrarlo

const char* kTabs[] = {"STATS", "DATA", "RADIO"};
constexpr int kTabCount = 3;

// Tipografía compartida (android/vr_text.h)
const uint8_t* glyphFor(char c) { return vrtext::glyph(c); }
std::string plain(const std::string& s) { return vrtext::plain(s); }

uint8_t kInk[4] = {60, 255, 120, 255};  // cambia con el color del Pip-Boy (pipboySetColor)
const uint8_t kPaper[4] = {6, 28, 12, 225};

void fill(std::vector<uint8_t>& px, int x0, int y0, int x1, int y1, const uint8_t col[4]) {
    for (int y = std::max(0, y0); y < std::min(kTexH, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(kTexW, x1); ++x) std::memcpy(&px[size_t(y * kTexW + x) * 4], col, 4);
}

// Borde de un píxel con el fondo: es lo que se repite en la pantalla del modelo fuera del menú
void edge(std::vector<uint8_t>& px) {
    fill(px, 0, 0, kTexW, 1, kPaper);
    fill(px, 0, kTexH - 1, kTexW, kTexH, kPaper);
    fill(px, 0, 0, 1, kTexH, kPaper);
    fill(px, kTexW - 1, 0, kTexW, kTexH, kPaper);
}

// Escribe en la fila de caracteres row a partir de la columna col; invert: tinta sobre fondo y al revés
void text(std::vector<uint8_t>& px, int col, int row, const std::string& s8, bool invert = false) {
    std::string s = plain(s8);
    for (size_t i = 0; i < s.size() && col + int(i) < kCols; ++i) {
        int cx = (col + int(i)) * kCellW, cy = row * kCellH;
        if (invert) fill(px, cx, cy, cx + kCellW, cy + kCellH, kInk);
        const uint8_t* g = glyphFor(s[i]);
        if (!g) continue;
        for (int gy = 0; gy < 7; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                if (g[gy] & (0x10 >> gx))
                    fill(px, cx + 1 + gx * kScale, cy + 1 + gy * kScale, cx + 1 + (gx + 1) * kScale,
                         cy + 1 + (gy + 1) * kScale, invert ? kPaper : kInk);
    }
}

void redraw(PipBoy& pb, const PipInfo& info, float fps) {
    std::vector<uint8_t>& px = pb.pixels;
    px.resize(size_t(kTexW) * kTexH * 4);
    fill(px, 0, 0, kTexW, kTexH, kPaper);
    // Pestañas
    int col = 1;
    for (int t = 0; t < kTabCount; ++t) {
        std::string name = std::string(" ") + kTabs[t] + " ";
        text(px, col, 0, name, t == pb.tab);
        col += int(name.size()) + 1;
    }
    fill(px, 0, kCellH + 2, kTexW, kCellH + 4, kInk);
    char buf[64];
    if (pb.tab == 0) {
        text(px, 1, 2, "LOCATION");
        text(px, 2, 3, info.cell);
        text(px, 1, 5, "POSITION (M)");
        std::snprintf(buf, sizeof(buf), "%.1f  %.1f  %.1f", info.pos[0] / 70.0f, info.pos[1] / 70.0f, info.pos[2] / 70.0f);
        text(px, 2, 6, buf);
        std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::snprintf(buf, sizeof(buf), "TIME       %02d:%02d", lt.tm_hour, lt.tm_min);
        text(px, 1, 8, buf);
        std::snprintf(buf, sizeof(buf), "FRAMES     %.0f/S", fps);
        text(px, 1, 9, buf);
    } else if (pb.tab == 1) {
        std::snprintf(buf, sizeof(buf), "CHARACTERS  %d", info.npcs);
        text(px, 1, 2, buf);
        std::snprintf(buf, sizeof(buf), "DOORS       %d", info.doors);
        text(px, 1, 3, buf);
        text(px, 1, 5, "INVENTORY, MAP AND QUESTS:");
        text(px, 1, 6, "COMING SOON");
    } else {
        text(px, 1, 2, "NO SIGNAL");
        text(px, 1, 4, "NO RADIO WITHOUT SOUND");
    }
    fill(px, 0, kTexH - kCellH - 4, kTexW, kTexH - kCellH - 2, kInk);
    text(px, 1, kTexH / kCellH - 1, "B: EXIT   X: TAB");
    // Líneas de barrido: una de cada tres filas algo más oscura
    for (int y = 0; y < kTexH; y += 3)
        for (int x = 0; x < kTexW; ++x) {
            uint8_t* p = &px[size_t(y * kTexW + x) * 4];
            p[0] = uint8_t(p[0] * 3 / 4);
            p[1] = uint8_t(p[1] * 3 / 4);
            p[2] = uint8_t(p[2] * 3 / 4);
        }
    edge(px);
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}

// Pantalla de un menú del personaje (src/world/char_menus.h): pestañas arriba, líneas con la seleccionada en
// negativo (y desplazadas para que se vea), información debajo y la ayuda en la última fila
// El mapa: el jugador en el centro (con su rumbo) y, a la escala del sitio elegido, lo que hay alrededor. Norte arriba.
void drawMap(std::vector<uint8_t>& px, const std::vector<f3::MapDot>& dots, int top, int bottom) {
    f3::MapDot me, to;
    for (const f3::MapDot& d : dots) {
        if (d.kind == 3) me = d, to = to.kind == 2 ? to : d;
        if (d.kind == 2) to = d;
    }
    const int cx = kTexW / 2, cy = (top + bottom) / 2, half = (bottom - top) / 2 - 6;
    const float far = std::max({std::fabs(to.x - me.x) * float(half) / float(cx - 6), std::fabs(to.y - me.y), 6000.0f});
    const float k = float(half) / far;
    auto box = [&](int x, int y, int r, const uint8_t* c) {
        if (x - r >= 0 && x + r < kTexW && y - r >= top && y + r < bottom) fill(px, x - r, y - r, x + r + 1, y + r + 1, c);
    };
    for (const f3::MapDot& d : dots) {
        if (d.kind == 3) continue;
        const float fx = (d.x - me.x) * k, fy = (d.y - me.y) * k;
        if (std::fabs(fx) > float(cx) || std::fabs(fy) > float(half + 6)) continue;
        const int x = cx + int(fx), y = cy - int(fy), r = d.kind == 2 ? 5 : 3;
        if (d.kind == 4) {  // objetivo de la misión activa: un aspa
            for (int i = -4; i <= 4; ++i) box(x + i, y + i, 1, kInk), box(x + i, y - i, 1, kInk);
            continue;
        }
        box(x, y, r, kInk);
        if (d.kind != 1) box(x, y, r - 2, kPaper);  // hueco: sin visitar, o el elegido
        if (d.kind == 2) box(x, y, 1, kInk);
    }
    for (int i = 0; i < 9; ++i) box(cx + int(std::sin(me.yaw) * float(i)), cy - int(std::cos(me.yaw) * float(i)), i < 4 ? 2 : 1, kInk);
}

void redrawMenu(PipBoy& pb, const f3::MenuScreen& m) {
    constexpr int kRows = kTexH / kCellH;
    std::vector<uint8_t>& px = pb.pixels;
    px.resize(size_t(kTexW) * kTexH * 4);
    fill(px, 0, 0, kTexW, kTexH, kPaper);
    int row = 0;
    pb.textHits = {};
    using Hit = f3::MenuHit;
    const auto cols = [&](float c) { return c * kCellW / kTexW; };
    const auto line = [&](int r) { return float(r * kCellH) / kTexH; };
    auto tabRow = [&](const std::vector<std::string>& tabs, int sel, int kind) {
        int col = 1;
        // Si no caben todas, desde la primera que deja ver la elegida
        int wide = 1;
        size_t from = size_t(std::clamp(sel, 0, int(tabs.size()) - 1));
        for (size_t t = from + 1; t-- > 0;) {
            wide += int(plain(tabs[t]).size()) + 2;
            if (wide > kCols) break;
            from = t;
        }
        for (size_t t = from; t < tabs.size(); ++t) {
            std::string name = std::string(" ") + tabs[t] + " ";
            if (col + int(plain(name).size()) > kCols) break;
            text(px, col, row, name, int(t) == sel);
            pb.textHits.add(cols(float(col)), line(row), cols(float(col + int(plain(name).size()))), line(row + 1), kind, int(t) - sel);
            col += int(plain(name).size());
        }
        ++row;
    };
    if (!m.title.empty()) text(px, 1, row++, m.title);
    if (!m.tabs.empty()) tabRow(m.tabs, m.tab, Hit::kTab);
    if (!m.subtabs.empty()) tabRow(m.subtabs, m.subtab, Hit::kSub);
    if (!m.filter.empty()) {
        const std::string f = "< " + m.filter + " >";
        text(px, 1, row, f);
        const float mid = 1 + float(f.size()) / 2;
        pb.textHits.add(0, line(row), cols(mid), line(row + 1), Hit::kSub, -1);
        pb.textHits.add(cols(mid), line(row), cols(2 + float(f.size())), line(row + 1), Hit::kSub, 1);
        text(px, kCols - 1 - int(m.load.size()), row, m.load);
        ++row;
    }
    fill(px, 0, row * kCellH - 2, kTexW, row * kCellH, kInk);
    // Información: hasta 4 filas, partida por palabras y por saltos de línea
    std::vector<std::string> info;
    // Con foto (128 x 96), los textos van a su derecha
    constexpr int kPhotoW = 128, kPhotoRows = 6, kPhotoCols = 12;
    const bool photo = m.picture && m.picture->width > 0 && m.picture->rgba.size() == size_t(m.picture->width) * size_t(m.picture->height) * 4;
    const int infoCol = photo ? kPhotoCols : 1;
    for (const std::string& t : m.map.empty() ? m.info : std::vector<std::string>(6, " ")) {
        size_t a = 0;
        while (!m.map.empty() && info.size() < 6) info.push_back("");  // sitio para el mapa
        while (a <= t.size() && info.size() < 4) {
            size_t b = t.find('\n', a);
            std::string part = t.substr(a, b == std::string::npos ? std::string::npos : b - a);
            if (!part.empty() && part.back() == '\r') part.pop_back();
            for (const std::string& w : vrtext::wrap(plain(part), kCols - 1 - infoCol))
                if (info.size() < 4) info.push_back(w);
            if (b == std::string::npos) break;
            a = b + 1;
        }
    }
    if (photo) info.resize(size_t(kPhotoRows));
    const int foot = kRows - (m.status.empty() ? 1 : 2);  // desde aquí, la ayuda y lo que va encima
    int listEnd = foot - (info.empty() ? 0 : int(info.size()) + 1);
    int visible = std::max(1, listEnd - row);
    int first = 0;
    if (m.selected >= visible) first = m.selected - visible + 1;
    static f3::KeptScroll kept;
    if (m.pointing) first = kept.place(m.title + m.filter + std::to_string(m.tab) + std::to_string(m.lines.size()), m.selected, visible, int(m.lines.size()), m.scroll, first);
    else kept.of.clear();
    if (int(m.lines.size()) > visible) pb.textHits.step = line(1);
    for (int i = first; i < int(m.lines.size()) && row < listEnd; ++i, ++row) {
        const f3::MenuLine& l = m.lines[size_t(i)];
        if (l.icon == f3::MenuLine::kRuler) {  // la regla, entera: con los dos espacios de las demás se cortaba el final
            text(px, 1, row, l.text);
            pb.textHits.add(cols(1), line(row) - 0.02f, cols(1 + float(l.text.size())), line(row + 1) + 0.02f, Hit::kSlide, i);
            continue;
        }
        std::string v = plain(l.value);
        std::string t = std::string(l.mark ? "* " : "  ") + plain(l.text);
        int room = kCols - 2 - int(v.size()) - 1;
        if (int(t.size()) > room) t.resize(size_t(std::max(0, room)));
        while (int(t.size()) < room) t += ' ';
        const std::string whole = t + " " + v;
        bool sel = i == m.selected;
        text(px, 1, row, whole, sel);
        if (l.selectable) {
            pb.textHits.add(0, line(row), 1, line(row + 1), Hit::kRow, i);
            if (v.size() > 2 && v.front() == '<' && v.back() == '>') {
                const float mid = float(kCols - 1) - float(v.size()) / 2;
                pb.textHits.add(cols(mid - std::max(4.0f, float(v.size()) / 2 + 1)), line(row), cols(mid), line(row + 1), Hit::kLess, i);
                pb.textHits.add(cols(mid), line(row), 1, line(row + 1), Hit::kMore, i);
            }
        }
        if (l.dim && !sel)  // apagado: tinta a media luz
            for (int y = row * kCellH; y < (row + 1) * kCellH; ++y)
                for (int x = 0; x < kTexW; ++x) {
                    uint8_t* p = &px[size_t(y * kTexW + x) * 4];
                    p[1] = uint8_t(p[1] / 2);
                }
    }
    if (!info.empty()) {
        int y0 = (foot - int(info.size())) * kCellH - 2;
        fill(px, 0, y0, kTexW, y0 + 2, kInk);
        for (size_t i = 0; i < info.size(); ++i) text(px, infoCol, foot - int(info.size()) + int(i), info[i]);
        if (photo) {
            // En el color de la pantalla, como todo lo demás
            const int x0 = 6, top = y0 + 3, high = kPhotoRows * kCellH - 3;
            for (int y = 0; y < high; ++y)
                for (int x = 0; x < kPhotoW; ++x) {
                    const uint8_t* c = &m.picture->rgba[(size_t(y * m.picture->height / high) * size_t(m.picture->width) + size_t(x * m.picture->width / kPhotoW)) * 4];
                    const int light = (c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8;
                    uint8_t* p = &px[size_t((top + y) * kTexW + x0 + x) * 4];
                    for (int k = 0; k < 3; ++k) p[k] = uint8_t(kPaper[k] + (kInk[k] - kPaper[k]) * light / 255);
                    p[3] = 255;
                }
        }
        if (!m.map.empty()) drawMap(px, m.map, y0 + 2, kTexH - kCellH - 2);
    }
    fill(px, 0, foot * kCellH - 2, kTexW, foot * kCellH, kInk);
    if (!m.status.empty()) text(px, 1, foot, m.status);
    text(px, 1, kRows - 1, m.footer);
    pb.textHits.footer(m.footer, line(kRows - 1), 1, [&](size_t i) { return cols(float(1 + int(i))); });
    for (int y = 0; y < kTexH; y += 3)
        for (int x = 0; x < kTexW; ++x) {
            uint8_t* p = &px[size_t(y * kTexW + x) * 4];
            p[0] = uint8_t(p[0] * 3 / 4);
            p[1] = uint8_t(p[1] * 3 / 4);
            p[2] = uint8_t(p[2] * 3 / 4);
        }
    edge(px);
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}

// La página del Pip-Boy: sus datos se recogen aquí (hilo del juego) y se pinta en otro. false: no hay menús del juego
bool updateView(PipBoy& pb, double now, bool opened) {
    using View = f3::PipboyView;
    if (pb.viewFailed || !pb.data) return false;
    f3::CharacterMenus& menus = pb.character->menus();
    if (pb.drawing.valid() && pb.drawing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::vector<uint8_t> px = pb.drawing.get();
        if (px.empty()) {
            pb.viewFailed = true;
            pb.drawnRevision = menus.revision() - 1;  // que se pinte el panel de texto
            F3LOG(ANDROID_LOG_WARN, "Pip-Boy: no están los menús del juego; sigue el panel de texto");
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, pb.viewTex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, View::kW, View::kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        pb.viewShown = true;
        pb.viewHits = pb.view->hits(), pb.viewHits.revision = pb.viewRevision;
        menus.setTextEnd(pb.view->textEnd());
    }
    const bool touched = opened || menus.revision() != pb.viewRevision;
    if (touched) pb.viewAgain = now + 0.4;
    // En los mapas, también al girar la cabeza: la flecha va con ella
    float yaw = pb.viewYaw;
    menus.mapHeading(yaw);
    const bool turned = std::fabs(std::remainder(yaw - pb.viewYaw, 6.2831853f)) > 0.07f && now > pb.viewTurned + 0.2;
    if (pb.drawing.valid() || (!touched && !turned && (pb.viewAgain == 0 || now < pb.viewAgain))) return true;
    if (!touched && now >= pb.viewAgain) pb.viewAgain = 0;
    pb.viewYaw = yaw, pb.viewTurned = now;
    pb.viewRevision = menus.revision();
    pb.drawing = std::async(std::launch::async, [&pb, data = pb.data, s = menus.pipState(), color = pb.color]() {
        std::vector<uint8_t> px;
        if (!pb.view) {
            auto v = std::make_shared<View>(*data);
            if (!v->load()) return px;
            pb.view = v;
        }
        pb.view->setColor(color.data());
        pb.view->render(s, px);
        return px;
    });
    return true;
}

// Lo mismo con los menús que van delante de la cabeza. opened: acaba de abrirse (lo pintado de antes ya no vale)
bool updateFront(PipBoy& pb, bool opened) {
    using View = f3::PauseView;
    if (pb.frontFailed || !pb.data) return false;
    f3::CharacterMenus& menus = pb.character->menus();
    if (opened) pb.frontPaint.open();
    if (pb.frontDrawing.valid() && pb.frontDrawing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::vector<uint8_t> px = pb.frontDrawing.get();
        if (px.empty()) {
            pb.frontFailed = true;
            pb.drawnRevision = menus.revision() - 1;
            pb.floatingSet = false;
            F3LOG(ANDROID_LOG_WARN, "pausa: no están las letras del juego; sigue el panel de texto");
            return false;
        }
        if (pb.frontPaint.done()) {
            glBindTexture(GL_TEXTURE_2D, pb.frontTex);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, View::kW, View::kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            pb.frontHits = pb.front->hits(), pb.frontHits.revision = pb.frontRevision;
        }
    }
    if (pb.frontDrawing.valid() || !pb.frontPaint.stale(menus.revision())) return true;
    pb.frontPaint.start(menus.revision()), pb.frontRevision = menus.revision();
    pb.frontDrawing = std::async(std::launch::async, [&pb, data = pb.data, s = menus.screen(), color = pb.color]() {
        std::vector<uint8_t> px;
        if (!pb.front) {
            auto v = std::make_shared<View>(*data);
            if (!v->ready()) return px;
            pb.front = v;
        }
        pb.front->render(s, color.data(), px);
        return px;
    });
    return true;
}

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        F3LOG(ANDROID_LOG_ERROR, "shader del menú: %s", log);
    }
    return s;
}

const char* kVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUv;
uniform mat4 uMvp;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
})";

const char* kFs = R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
uniform sampler2D uTex;
out vec4 oColor;
void main() { oColor = texture(uTex, vUv, -0.5); })";  // algo más nítida que lo que tocaría: es letra pequeña

void mul(const float* a, const float* b, float* r) {  // r = a · b, en columnas
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + rr] * b[c * 4 + k];
            r[c * 4 + rr] = s;
        }
}

}  // namespace

void pipboyCreateActions(PipBoy& pb, XrInstance instance, XrSession session, XrActionSet set,
                         std::vector<XrActionSuggestedBinding>& bindings) {
    XrPath left;
    xrStringToPath(instance, "/user/hand/left", &left);
    XrActionCreateInfo ac{XR_TYPE_ACTION_CREATE_INFO};
    ac.actionType = XR_ACTION_TYPE_POSE_INPUT;
    ac.countSubactionPaths = 1;
    ac.subactionPaths = &left;
    std::strcpy(ac.actionName, "mano_izquierda");
    std::strcpy(ac.localizedActionName, "Left hand");
    xrCreateAction(set, &ac, &pb.poseAction);
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    ac.countSubactionPaths = 0;
    ac.subactionPaths = nullptr;
    std::strcpy(ac.actionName, "menu");
    std::strcpy(ac.localizedActionName, "Back or close menu");
    xrCreateAction(set, &ac, &pb.backAction);
    std::strcpy(ac.actionName, "menu_pestana");
    std::strcpy(ac.localizedActionName, "Reload, or map in the Pip-Boy");
    xrCreateAction(set, &ac, &pb.tabAction);
    std::strcpy(ac.actionName, "menu_mas");
    std::strcpy(ac.localizedActionName, "Open Pip-Boy and more options");
    xrCreateAction(set, &ac, &pb.moreAction);
    std::strcpy(ac.actionName, "pausa");
    std::strcpy(ac.localizedActionName, "Pause");
    xrCreateAction(set, &ac, &pb.pauseAction);
    std::strcpy(ac.actionName, "menu_aceptar");
    std::strcpy(ac.localizedActionName, "Accept in menu");
    xrCreateAction(set, &ac, &pb.acceptAction);
    ac.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
    std::strcpy(ac.actionName, "menu_mover");
    std::strcpy(ac.localizedActionName, "Move in menu");
    xrCreateAction(set, &ac, &pb.navAction);
    std::strcpy(ac.actionName, "mapa_mover");
    std::strcpy(ac.localizedActionName, "Pan map");
    xrCreateAction(set, &ac, &pb.panAction);
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    std::strcpy(ac.actionName, "pestana_anterior");
    std::strcpy(ac.localizedActionName, "Previous tab in menu");
    xrCreateAction(set, &ac, &pb.prevAction);
    std::strcpy(ac.actionName, "pestana_siguiente");
    std::strcpy(ac.localizedActionName, "Next tab in menu");
    xrCreateAction(set, &ac, &pb.nextAction);

    // Y abre el Pip-Boy y B lo cierra (o vuelve atrás); sin menú, B es saltar (main.cpp). X va al mapa (solo con el Pip-Boy abierto).
    XrPath grip, b, x, y;
    xrStringToPath(instance, "/user/hand/left/input/y/click", &y);
    bindings.push_back({pb.moreAction, y});
    XrPath menu;
    xrStringToPath(instance, "/user/hand/left/input/menu/click", &menu);
    bindings.push_back({pb.pauseAction, menu});
    xrStringToPath(instance, "/user/hand/left/input/grip/pose", &grip);
    xrStringToPath(instance, "/user/hand/right/input/b/click", &b);
    xrStringToPath(instance, "/user/hand/left/input/x/click", &x);
    bindings.push_back({pb.poseAction, grip});
    bindings.push_back({pb.backAction, b});
    bindings.push_back({pb.tabAction, x});
    // Menús (main.cpp no los usa mientras pipboyCapturesInput)
    XrPath list, stick, aClick, trigger, leftTrigger;
    xrStringToPath(instance, "/user/hand/left/input/thumbstick", &list);
    xrStringToPath(instance, "/user/hand/right/input/thumbstick", &stick);
    xrStringToPath(instance, "/user/hand/left/input/trigger/value", &leftTrigger);
    xrStringToPath(instance, "/user/hand/right/input/a/click", &aClick);
    xrStringToPath(instance, "/user/hand/right/input/trigger/value", &trigger);
    bindings.push_back({pb.navAction, list});
    bindings.push_back({pb.panAction, stick});
    bindings.push_back({pb.acceptAction, aClick});
    bindings.push_back({pb.prevAction, leftTrigger});
    bindings.push_back({pb.nextAction, trigger});

    XrActionSpaceCreateInfo si{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    si.action = pb.poseAction;
    si.subactionPath = left;
    si.poseInActionSpace.orientation.w = 1;
    xrCreateActionSpace(session, &si, &pb.handSpace);
}

void pipboyInitGl(PipBoy& pb) {
    pb.program = glCreateProgram();
    glAttachShader(pb.program, compileShader(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()));
    glAttachShader(pb.program, compileShader(GL_FRAGMENT_SHADER, kFs));
    glLinkProgram(pb.program);
    pb.uMvp = glGetUniformLocation(pb.program, "uMvp");
    pb.uTex = glGetUniformLocation(pb.program, "uTex");

    // Cuadro centrado en el origen: derecha del texto = +X, arriba = +Y, mirando a +Z
    const float hw = kAspect / 2, hh = 0.5f;
    // posición (x, y, z) + uv; v = 0 arriba
    const float v[] = {
        -hw, -hh, 0, 0, 1,  hw, -hh, 0, 1, 1,  hw, hh, 0, 1, 0,
        -hw, -hh, 0, 0, 1,  hw, hh,  0, 1, 0,  -hw, hh, 0, 0, 0,
    };
    glGenVertexArrays(1, &pb.vao);
    glBindVertexArray(pb.vao);
    glGenBuffers(1, &pb.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, pb.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)12);
    glBindVertexArray(0);

    glGenTextures(1, &pb.tex);
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, kTexW, kTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenTextures(1, &pb.viewTex);
    glBindTexture(GL_TEXTURE_2D, pb.viewTex);
    glTexStorage2D(GL_TEXTURE_2D, 10, GL_SRGB8_ALPHA8, f3::PipboyView::kW, f3::PipboyView::kH);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenTextures(1, &pb.frontTex);
    glBindTexture(GL_TEXTURE_2D, pb.frontTex);
    glTexStorage2D(GL_TEXTURE_2D, 4, GL_SRGB8_ALPHA8, f3::PauseView::kW, f3::PauseView::kH);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void pipboyUpdate(PipBoy& pb, XrSession session, XrSpace space, XrTime displayTime, double now, const PipInfo& info) {
    static double lastNow = 0, fps = 0;
    const float step = lastNow > 0 ? float(std::clamp(now - lastNow, 0.0, 0.1)) : 0.0f;
    if (lastNow > 0 && now > lastNow) fps = fps * 0.95 + (1.0 / (now - lastNow)) * 0.05;
    lastNow = now;

    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    XrActionStateBoolean b{XR_TYPE_ACTION_STATE_BOOLEAN};
    bool changed = false;
    gi.action = pb.backAction;
    HandInput::get().boolean(session, &gi, &b);
    bool down = b.isActive && b.currentState;
    bool backEdge = down && !pb.backLatched;
    pb.backLatched = down;
    f3::CharacterSystem* cs = pb.character;
    // B: atrás en un contenedor o cierra el Pip-Boy; no abre nada (sin menú, salta)
    if (backEdge && !cs) pb.open = false;
    else if (backEdge && cs->menus().open()) cs->menus().input(f3::MenuInput::Back);
    gi.action = pb.tabAction;
    b = {XR_TYPE_ACTION_STATE_BOOLEAN};
    HandInput::get().boolean(session, &gi, &b);
    down = b.isActive && b.currentState;
    if (down && !pb.tabLatched && cs && cs->menus().open()) cs->menus().input(f3::MenuInput::Map);
    else if (down && !pb.tabLatched && pb.open) {
        pb.tab = (pb.tab + 1) % kTabCount;
        changed = true;
    }
    pb.tabLatched = down;
    gi.action = pb.moreAction;
    b = {XR_TYPE_ACTION_STATE_BOOLEAN};
    HandInput::get().boolean(session, &gi, &b);
    down = b.isActive && b.currentState;
    // Y: con un menú abierto, más opciones. Si no, al soltarlo abre el Pip-Boy (por el mundo, para que pare el juego), y si
    // se mantiene, la luz. Cada pulsación hace una sola cosa
    constexpr double kLightHold = 0.4;
    if (cs && cs->menus().open()) {
        if (down && !pb.moreLatched) cs->menus().input(f3::MenuInput::Alt);
        pb.moreSince = -1;
    } else if (down && !pb.moreLatched) {
        if (!cs) pb.open = changed = true;
        else if (cs->pipBoyAvailable()) pb.moreSince = now;
    } else if (down && pb.moreSince >= 0 && now - pb.moreSince >= kLightHold) {
        pb.moreSince = -1;
        if (pb.toggleLight) pb.toggleLight();
    } else if (!down && pb.moreSince >= 0) {
        pb.moreSince = -1;
        if (!(pb.requestOpen && pb.requestOpen())) cs->open(f3::GameMenu::kPipboy, 0, nullptr);
    }
    pb.moreLatched = down;
    // Botón de menú: la pausa (o cerrarla), al soltarlo; mantenido, el mapa
    gi.action = pb.pauseAction;
    b = {XR_TYPE_ACTION_STATE_BOOLEAN};
    HandInput::get().boolean(session, &gi, &b);
    down = b.isActive && b.currentState;
    if (cs && cs->menus().open()) {
        if (down && !pb.pauseLatched) {
            if (cs->menus().kind() == f3::CharacterMenus::kPause) cs->menus().input(f3::MenuInput::Back);
            else cs->openPauseMenu();
        }
        pb.pauseSince = -1;
    } else if (cs && down && !pb.pauseLatched) {
        pb.pauseSince = now;
    } else if (cs && down && pb.pauseSince >= 0 && now - pb.pauseSince >= kLightHold && cs->pipBoyAvailable()) {
        pb.pauseSince = -1;
        if (!(pb.requestOpen && pb.requestOpen())) cs->open(f3::GameMenu::kPipboy, 0, nullptr);
        if (cs->menus().kind() == f3::CharacterMenus::kPipBoy) cs->menus().openMap();
    } else if (cs && !down && pb.pauseSince >= 0) {
        pb.pauseSince = -1;
        cs->openPauseMenu();
    }
    pb.pauseLatched = down;
    if (cs) cs->menus().setPointing(HandInput::get().on());
    // Menús del personaje: stick (con repetición al mantenerlo) y aceptar
    if (cs && cs->menus().open()) {
        XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};
        gi.action = pb.navAction;
        HandInput::get().stick(session, &gi, &v);
        float x = v.isActive ? v.currentState.x : 0, y = v.isActive ? v.currentState.y : 0;
        v = {XR_TYPE_ACTION_STATE_VECTOR2F};
        gi.action = pb.panAction;
        HandInput::get().stick(session, &gi, &v);
        if (v.isActive && !pb.grabbing) {  // agarrando el panel, el derecho cambia su tamaño
            const float px = v.currentState.x, py = v.currentState.y;
            if (cs->menus().mapShown() || (cs->menus().questsShown() && std::fabs(py) >= std::fabs(px))) cs->menus().pan(px, py, step);
            else if (std::max(std::fabs(px), std::fabs(py)) > std::max(std::fabs(x), std::fabs(y))) x = px, y = py;
        }
        int dir = std::fabs(y) > 0.6f ? (y > 0 ? 1 : 2) : std::fabs(x) > 0.6f ? (x > 0 ? 3 : 4) : 0;
        int lastDir = std::fabs(pb.navLast[1]) > 0.6f ? (pb.navLast[1] > 0 ? 1 : 2)
                      : std::fabs(pb.navLast[0]) > 0.6f ? (pb.navLast[0] > 0 ? 3 : 4) : 0;
        if (dir && (dir != lastDir || now >= pb.navRepeat)) {
            static const f3::MenuInput kDir[5] = {f3::MenuInput::Up, f3::MenuInput::Up, f3::MenuInput::Down,
                                                  f3::MenuInput::Right, f3::MenuInput::Left};
            cs->menus().input(kDir[dir]);
            pb.navRepeat = now + (dir != lastDir ? 0.45 : 0.15);
        }
        pb.navLast[0] = x;
        pb.navLast[1] = y;
        XrActionStateBoolean ab{XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = pb.acceptAction;
        HandInput::get().boolean(session, &gi, &ab);
        bool acc = ab.isActive && ab.currentState;
        if (acc && !pb.acceptLatched) cs->menus().input(f3::MenuInput::Accept);
        pb.acceptLatched = acc;
        const auto tab = [&](XrAction action, bool& latched, f3::MenuInput in) {
            XrActionStateBoolean t{XR_TYPE_ACTION_STATE_BOOLEAN};
            gi.action = action;
            HandInput::get().boolean(session, &gi, &t);
            const bool on = t.isActive && t.currentState;
            if (on && !latched && cs->menus().open()) cs->menus().input(in);
            latched = on;
        };
        tab(pb.prevAction, pb.prevLatched, f3::MenuInput::PrevTab);
        tab(pb.nextAction, pb.nextLatched, f3::MenuInput::NextTab);
    } else {
        pb.acceptLatched = pb.prevLatched = pb.nextLatched = true;  // la pulsación que abrió el menú no cuenta
    }

    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    pb.handValid = false;
    if (XR_SUCCEEDED(HandInput::get().locate(pb.handSpace, space, displayTime, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
        (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        const XrQuaternionf& q = loc.pose.orientation;
        float x = q.x, y = q.y, z = q.z, w = q.w;
        float* m = pb.hand;
        m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y + w * z);     m[2] = 2 * (x * z - w * y);     m[3] = 0;
        m[4] = 2 * (x * y - w * z);     m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z + w * x);     m[7] = 0;
        m[8] = 2 * (x * z + w * y);     m[9] = 2 * (y * z - w * x);     m[10] = 1 - 2 * (x * x + y * y); m[11] = 0;
        m[12] = loc.pose.position.x;    m[13] = loc.pose.position.y;    m[14] = loc.pose.position.z;    m[15] = 1;
        pb.handValid = true;
    }

    if (cs) {
        bool was = pb.open;
        pb.open = cs->menus().open();
        // El panel de texto queda para los otros menús (contenedores, habilidades, pausa...) y mientras llega la primera
        // página pintada
        const bool pip = pb.open && cs->menus().kind() == f3::CharacterMenus::kPipBoy && updateView(pb, now, !was || !pb.showView);
        pb.showView = pip;
        const bool front = pb.open && cs->menus().floats() && updateFront(pb, !was || !pb.showFront);
        if (front != pb.showFront) pb.floatingSet = false;  // el otro panel tiene otro sitio
        pb.showFront = front;
        if (pb.open && !front && !(pip && pb.viewShown) && (!was || cs->menus().revision() != pb.drawnRevision)) {
            redrawMenu(pb, cs->menus().screen());
            pb.drawnRevision = pb.textHits.revision = cs->menus().revision();
        }
        if (!pb.open) pb.floatingSet = false;
    } else if (pb.open && (changed || now >= pb.nextRedraw)) {
        redraw(pb, info, float(fps));
        pb.nextRedraw = now + 0.5;
    }
}

// Inversa de una matriz afín (rotación · escala + traslación), en columnas
void inverseAffine(const float* m, float* o) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    float k = std::fabs(det) > 1e-12f ? 1.0f / det : 0.0f;
    float r[9] = {A * k, -(b * i - c * h) * k, (b * f - c * e) * k,
                  B * k, (a * i - c * g) * k,  -(a * f - c * d) * k,
                  C * k, -(a * h - b * g) * k, (a * e - b * d) * k};  // en filas
    std::memset(o, 0, 16 * sizeof(float));
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) o[col * 4 + row] = r[row * 3 + col];
    for (int row = 0; row < 3; ++row)
        o[12 + row] = -(o[row] * m[12] + o[4 + row] * m[13] + o[8 + row] * m[14]);
    o[15] = 1;
}

void pipboySetDefault(PipBoy& pb, const float offset[16]) {
    std::memcpy(pb.base, offset, sizeof(pb.base));
    pb.hasBase = true;
    if (pb.offsetSaved || pb.grabbing) return;
    std::memcpy(pb.offset, offset, sizeof(pb.offset));
    pb.hasOffset = true;
}

void pipboyFit(PipBoy& pb, const float pivot[3], float size) {
    pb.size = size;
    if (!pb.offsetSaved || pb.grabbing || pb.offsetSize == size) return;
    const float k = size / pb.offsetSize;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) pb.offset[c * 4 + r] *= k;
    for (int r = 0; r < 3; ++r) pb.offset[12 + r] = pivot[r] + (pb.offset[12 + r] - pivot[r]) * k;
    pb.offsetSize = size;  // el fichero se queda como estaba, con su tamaño
}

void pipboySetScreen(PipBoy& pb, const void* owner, const std::vector<float>& mesh) {
    if (pb.screenOf == owner) return;
    pb.screenOf = owner;
    pb.meshCount = GLsizei(mesh.size() / 5);
    if (!pb.meshCount) return;
    if (!pb.meshVao) {
        glGenVertexArrays(1, &pb.meshVao);
        glGenBuffers(1, &pb.meshVbo);
    }
    glBindVertexArray(pb.meshVao);
    glBindBuffer(GL_ARRAY_BUFFER, pb.meshVbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(mesh.size() * sizeof(float)), mesh.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)12);
    glBindVertexArray(0);
}

void pipboySetMenus(PipBoy& pb, const f3::MenuLook& look) {
    if (look == pb.look) return;
    pb.look = look;
    pb.floatingSet = false;  // se vuelve a colocar
}

void pipboySetColor(PipBoy& pb, const float rgb[3], bool factory) {
    const std::array<float, 3> c{rgb[0], rgb[1], rgb[2]};
    if (c == pb.color) return;
    pb.color = c;
    static const uint8_t kGreen[3] = {60, 255, 120};  // el del panel de texto, un poco más claro que el de los menús
    for (int i = 0; i < 3; ++i) kInk[i] = factory ? kGreen[i] : uint8_t(c[size_t(i)]);
    if (pb.character) pb.character->menus().touch();
}

void pipboyIgnoreHeld(PipBoy& pb) {
    pb.backLatched = pb.tabLatched = pb.moreLatched = pb.pauseLatched = pb.acceptLatched = true;
    pb.moreSince = -1;
}

void pipboyLoad(PipBoy& pb, const std::string& path) {
    pb.savePath = path;
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return;
    float m[16];
    int n = 0;
    while (n < 16 && std::fscanf(f, "%f", &m[n]) == 1) ++n;
    // Al final, el tamaño del Pip-Boy con el que se guardó; las de antes de poder cambiarlo no lo llevan
    float size = 1;
    if (n < 16 || std::fscanf(f, "%f", &size) != 1 || !(size > 0.1f && size < 10)) size = 1;
    std::fclose(f);
    if (n == 16) {
        pb.offsetSize = size;
        std::memcpy(pb.offset, m, sizeof(m));
        pb.hasOffset = pb.offsetSaved = true;
        F3LOG(ANDROID_LOG_INFO, "Pip-Boy: colocación guardada leída de %s", path.c_str());
    }
}

static void saveOffset(const PipBoy& pb) {
    if (pb.savePath.empty()) return;
    FILE* f = std::fopen(pb.savePath.c_str(), "w");
    if (!f) return;
    for (int i = 0; i < 16; ++i) std::fprintf(f, "%.6f%c", pb.offset[i], i % 4 == 3 ? '\n' : ' ');
    std::fprintf(f, "%.6f\n", pb.offsetSize);
    std::fclose(f);
    F3LOG(ANDROID_LOG_INFO, "Pip-Boy: colocación guardada en %s", pb.savePath.c_str());
}

// La colocación elegida ya no es la de una pantalla de muñeca: está a más de un alcance de la del modelo (con la mano en el
// Pip-Boy no se podría volver a agarrar), vista por detrás, o tan pequeña o tan grande que no se lee
static bool offWrist(const PipBoy& pb, const float forearm[16]) {
    if (!pb.hasBase) return false;
    float base[16], now[16];
    mul(forearm, pb.base, base);
    mul(forearm, pb.offset, now);
    float away = 0, facing = 0, was = 0, is = 0;
    for (int i = 0; i < 3; ++i) {
        away += (now[12 + i] - base[12 + i]) * (now[12 + i] - base[12 + i]);
        facing += now[8 + i] * base[8 + i];
        was += base[i] * base[i], is += now[i] * now[i];
    }
    const float reach = kGrabReach * std::max(1.0f, pb.size), k = std::sqrt(is / std::max(was, 1e-12f));
    return !(away <= reach * reach && facing > 0 && k > 0.4f && k < 4.0f);  // así, un NaN del fichero también cuenta
}

// De vuelta a la pantalla del modelo, y sin colocación guardada
static void backToWrist(PipBoy& pb) {
    std::memcpy(pb.offset, pb.base, sizeof(pb.offset));
    pb.offsetSaved = false;
    if (!pb.savePath.empty()) std::remove(pb.savePath.c_str());
    F3LOG(ANDROID_LOG_INFO, "Pip-Boy: colocación fuera de la muñeca; vuelve a la pantalla del modelo");
}

bool pipboyFollow(PipBoy& pb, bool forearmValid, const float forearm[16], bool handValid, const float rightHand[16],
                  bool grip, float stickY, float dt) {
    bool started = false;
    bool edge = grip && !pb.grabLatched;
    pb.grabLatched = grip;
    // La muerte y la pausa van delante de la cabeza aunque haya antebrazo
    const bool floatMenu = pb.character && (pb.large || pb.character->menus().floats());
    const bool wrist = forearmValid && pb.hasOffset && !floatMenu;
    // Si lo agarrado se cierra o cambia de sitio (de la cabeza a la muñeca o al revés), se suelta sin guardar nada: antes, al
    // cerrar la pausa o el Pip-Boy grande sin soltar el grip, su sitio en el aire quedaba como el de la muñeca para siempre
    if (pb.grabbing && (!pb.open || (pb.grabFloating ? !pb.floatingSet || wrist : !wrist))) pb.grabbing = false;
    if (wrist && !pb.grabbing && pb.offsetSaved && offWrist(pb, forearm)) backToWrist(pb);
    if (wrist) mul(forearm, pb.offset, pb.anchor), pb.floatingSet = false;
    pb.anchorValid = wrist;
    if (!pb.anchorValid && pb.open && pb.headValid) {
        // Sin antebrazo (bebé, o el cuerpo aún no está): el menú queda quieto delante de la cabeza, a 0,6 m, en
        // horizontal, con 0,5 m de ancho. La pausa y los que son como ella, algo más lejos y más grandes (PauseView)
        if (!pb.floatingSet) {
            float fx = -pb.head[8], fz = -pb.head[10];
            float l = std::sqrt(fx * fx + fz * fz);
            if (l < 1e-3f) fx = 0, fz = -1, l = 1;
            fx /= l, fz /= l;
            // El cuadro mide 1,5 x 1: sx, sy lo llevan al tamaño del panel
            using View = f3::PauseView;
            const bool big = pb.showFront || pb.large;
            const float near = big ? View::kAway : 0.6f, normal = big ? View::kWide : 0.5f, away = near * pb.look.distance;
            const float wide = normal * pb.look.sizeFor(normal / 2 / near), sx = wide / kAspect;
            const float sy = pb.showFront ? wide * float(View::kH) / float(View::kW)
                             : pb.showView ? wide * float(f3::PipboyView::kH) / float(f3::PipboyView::kW) : sx;
            float* m = pb.floating;
            std::memset(m, 0, sizeof(pb.floating));
            m[0] = -fz * sx; m[2] = fx * sx;   // derecha
            m[5] = sy;                       // arriba
            m[8] = -fx * sx; m[10] = -fz * sx; // hacia la cabeza
            m[12] = pb.head[12] + fx * away;
            m[13] = pb.head[13] - 0.1f;
            m[14] = pb.head[14] + fz * away;
            m[15] = 1;
            pb.floatingSet = true;
        }
        std::memcpy(pb.anchor, pb.floating, sizeof(pb.anchor));
        pb.anchorValid = true;
    }
    if (!pb.grabbing && edge && pb.open && pb.anchorValid && handValid) {
        float dx = rightHand[12] - pb.anchor[12], dy = rightHand[13] - pb.anchor[13], dz = rightHand[14] - pb.anchor[14];
        const float reach = kGrabReach * std::max(1.0f, pb.size);
        if (dx * dx + dy * dy + dz * dz < reach * reach) {
            float inv[16];
            inverseAffine(rightHand, inv);
            mul(inv, pb.anchor, pb.grabRel);
            pb.grabbing = true;
            pb.grabFloating = !wrist;
            started = true;
        }
    }
    if (pb.grabbing) {
        if (handValid) {
            // Stick derecho arriba o abajo: más grande o más pequeño (alrededor de su centro)
            if (std::fabs(stickY) > 0.2f) {
                float f = 1.0f + stickY * 0.8f * dt;
                for (int c = 0; c < 3; ++c)
                    for (int r = 0; r < 3; ++r) pb.grabRel[c * 4 + r] *= f;
            }
            mul(rightHand, pb.grabRel, pb.anchor);
            pb.anchorValid = true;
        }
        if (!grip) {
            pb.grabbing = false;
            if (pb.grabFloating) std::memcpy(pb.floating, pb.anchor, sizeof(pb.floating));  // ahí se queda hasta cerrarlo
            else {
                float inv[16];
                inverseAffine(forearm, inv);
                mul(inv, pb.anchor, pb.offset);
                pb.offsetSaved = true;
                pb.offsetSize = pb.size;
                // Soltarlo lejos de la muñeca lo devuelve a su sitio
                if (offWrist(pb, forearm)) {
                    backToWrist(pb);
                    mul(forearm, pb.offset, pb.anchor);
                } else {
                    saveOffset(pb);
                }
            }
        }
    }
    return started;
}

void pipboyDraw(const PipBoy& pb, const float viewProj[16]) {
    const bool view = pb.showView && pb.viewShown;
    if (!(pb.open || pb.grabbing) || !pb.anchorValid || (pb.showFront ? !pb.frontPaint.shown() : pb.pixels.empty() && !view)) return;
    float mvp[16];
    mul(viewProj, pb.anchor, mvp);
    glUseProgram(pb.program);
    glUniformMatrix4fv(pb.uMvp, 1, GL_FALSE, mvp);
    glUniform1i(pb.uTex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, pb.showFront ? pb.frontTex : view ? pb.viewTex : pb.tex);
    // Con profundidad: queda encajado en el modelo del Pip-Boy (va un poco por encima de su pantalla)
    // Delante de la cabeza no: una pared o un mueble cercano lo taparía y parecería que no se abre.
    if (pb.floatingSet) glDisable(GL_DEPTH_TEST);
    else glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const bool curved = pb.meshCount > 0 && !pb.floatingSet;
    glBindVertexArray(curved ? pb.meshVao : pb.vao);
    glDrawArrays(GL_TRIANGLES, 0, curved ? pb.meshCount : 6);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

bool pipboyPointPanel(const PipBoy& pb, f3::MenuPointer::Panel& p) {
    const bool view = pb.showView && pb.viewShown;
    if (!pb.character || !pb.open || !pb.anchorValid || pb.grabbing || (pb.showFront ? !pb.frontPaint.shown() : pb.pixels.empty() && !view)) return false;
    p.hits = pb.showFront ? &pb.frontHits : view ? &pb.viewHits : &pb.textHits;
    p.id = p.hits, p.model = pb.anchor, p.halfW = kAspect / 2, p.halfH = 0.5f, p.near = !pb.floatingSet;
    p.busy = int32_t(p.hits->revision - pb.pointWait) < 0;
    return true;
}

void pipboyPoint(PipBoy& pb, const f3::MenuPointer::Out& o) {
    using Hit = f3::MenuHit;
    using In = f3::MenuInput;
    if (!pb.character || !pb.character->menus().open()) return;
    f3::CharacterMenus& m = pb.character->menus();
    const bool view = !pb.showFront && pb.showView && pb.viewShown;  // sus renglones van contados; los de los otros, por línea
    const auto select = [&](int i) { view ? m.pointRow(i) : m.pointLine(i); };
    if (o.settled >= 0) select(o.settled);
    if (o.scroll) m.pointScroll(o.scroll, o.text);
    if (o.pan[0] != 0 || o.pan[1] != 0) m.pointMap(o.pan[0], o.pan[1]);
    if (o.slide >= 0) m.pointPin(o.slide);
    if (!o.click) return;
    const int i = o.hit.index;
    switch (o.hit.kind) {
    case Hit::kRow: select(i), m.input(In::Accept); break;
    case Hit::kPick:
    case Hit::kDot: m.pointRow(i); break;
    case Hit::kButton: m.input(In(i)); break;
    case Hit::kTab: m.pointTab(i, 0); break;
    case Hit::kSub: m.pointTab(0, i); break;
    case Hit::kLess: select(i), m.input(In::Left); break;
    case Hit::kMore: select(i), m.input(In::Right); break;
    case Hit::kLimb: m.pointLimb(i); break;
    default: break;
    }
    pb.pointWait = m.revision();
}

bool pipboyCapturesInput(const PipBoy& pb) { return pb.character && pb.character->menus().open(); }

void pipboySetHead(PipBoy& pb, const float headStage[16]) {
    std::memcpy(pb.head, headStage, sizeof(pb.head));
    pb.headValid = true;
}
