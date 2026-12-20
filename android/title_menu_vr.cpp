#include "title_menu_vr.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/dds.h"
#include "data/esm.h"
#include "world/cell.h"
#include "world/esm_text.h"

namespace {

constexpr int kW = 1024, kH = 640;
// Orden del menú principal del juego; el rótulo de cada uno es su GMST del ESM del jugador
constexpr const char* kMainKeys[6] = {"sContinue", "sNew", "sLoad", "sSettings", "sCrew", "sQuit"};
// Por si el ESM no los trae (sería otra versión): los del motor, en español
constexpr const char* kFallback[6] = {"Continuar", "Nueva", "Cargar", "Ajustes", "Créditos", "Salir"};
constexpr uint8_t kPaper[4] = {0, 0, 0, 255};
constexpr uint8_t kInk[4] = {26, 255, 128, 255};      // el color de la interfaz del Pip-Boy (verde por defecto)
constexpr uint8_t kDim[4] = {13, 128, 64, 255};
constexpr uint8_t kBox[4] = {4, 40, 20, 255};  // fondo del elegido (el lienzo no mezcla: opaco)
constexpr int kVisibleSaves = 8, kVisibleCredits = 22;

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

}  // namespace

std::string TitleMenuVr::gmstString(const f3::EsmFile& esm, const char* edid) {
    std::vector<f3::SubRecord> subs;
    std::vector<uint8_t> scratch;
    const size_t n = std::strlen(edid);
    for (const f3::Record& r : esm.records()) {
        if (r.type != f3::fourcc("GMST") || !esm.subRecords(r, subs, scratch)) continue;
        bool match = false;
        for (const f3::SubRecord& s : subs)
            if (s.type == f3::fourcc("EDID")) match = s.size >= n && strncasecmp(reinterpret_cast<const char*>(s.data), edid, n) == 0 &&
                                                      (s.size == n || s.data[n] == 0);
        if (!match) continue;
        for (const f3::SubRecord& s : subs)
            if (s.type == f3::fourcc("DATA")) return f3::cp1252ToUtf8(s.data, s.size);
    }
    return {};
}

void TitleMenuVr::open(std::vector<std::pair<std::string, std::string>> saves) {
    saves_ = std::move(saves);
    open_ = true;
    page_ = Page::kMain;
    sel_ = first_ = 0;
    anchored_ = false;
    selLatched_ = backLatched_ = true;
    choice_ = Choice::kNone;
    dirty_ = true;
}

void TitleMenuVr::close() { open_ = false; }

void TitleMenuVr::setData(const f3::EsmFile& esm, f3::GameData& data) {
    for (int i = 0; i < 6; ++i) {
        labels_[i] = gmstString(esm, kMainKeys[i]);
        if (labels_[i].empty()) labels_[i] = kFallback[i];
    }
    loadTitle_ = gmstString(esm, "sLoadGame");
    if (loadTitle_.empty()) loadTitle_ = labels_[2];
    std::vector<uint8_t> bytes;
    f3::Image img;
    if (data.read("textures\\interface\\shared\\title.dds", bytes) && f3::decodeDds(bytes.data(), bytes.size(), img, 1024) &&
        !img.rgba.empty()) {
        titleW_ = img.width;
        titleH_ = img.height;
        title_ = std::move(img.rgba);
    }
    haveData_ = true;
    dirty_ = true;
}

void TitleMenuVr::setCredits(std::string text) {
    credits_.clear();
    std::string line;
    for (char c : text) {
        if (c == '\r') continue;
        if (c == '\n') {
            for (auto& w : vrtext::wrap(line, 56)) credits_.push_back(w);
            if (line.empty()) credits_.push_back("");
            line.clear();
        } else {
            line += c;
        }
    }
    if (!line.empty()) credits_.push_back(line);
}

std::vector<int> TitleMenuVr::mainItems() const {
    std::vector<int> out;
    for (int i = 0; i < 6; ++i) {
        if ((i == 0 || i == 2) && saves_.empty()) continue;
        if (i == 4 && credits_.empty()) continue;
        out.push_back(i);
    }
    return out;
}

void TitleMenuVr::update(const XrPosef& head, float stickY, bool select, bool back) {
    if (!open_) return;
    if (!anchored_) {
        // Delante de donde se mira al abrir, a la altura de los ojos (como la pantalla del vídeo)
        const XrQuaternionf& q = head.orientation;
        const float fx = -2 * (q.x * q.z + q.w * q.y), fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
        yaw_ = std::atan2(-fx, -fz);
        anchor_[0] = head.position.x;
        anchor_[1] = head.position.y;
        anchor_[2] = head.position.z;
        anchored_ = true;
    }
    if (!haveData_) return;  // hasta tener los rótulos de la copia del jugador no se elige nada
    const int count = page_ == Page::kMain ? int(mainItems().size()) : page_ == Page::kLoad ? int(saves_.size()) : 0;
    const bool up = stickY > 0.6f, down = stickY < -0.6f;
    if ((up || down) && !stickLatched_) {
        if (page_ == Page::kCredits) {
            first_ = std::clamp(first_ + (down ? 4 : -4), 0, std::max(0, int(credits_.size()) - kVisibleCredits));
        } else if (count > 0) {
            sel_ = (sel_ + (down ? 1 : count - 1)) % count;
            if (sel_ < first_) first_ = sel_;
            if (sel_ >= first_ + kVisibleSaves) first_ = sel_ - kVisibleSaves + 1;
        }
        dirty_ = true;
    }
    stickLatched_ = up || down;
    const bool pick = select && !selLatched_, goBack = back && !backLatched_;
    selLatched_ = select;
    backLatched_ = back;
    if (goBack && page_ != Page::kMain) {
        page_ = Page::kMain;
        sel_ = first_ = 0;
        dirty_ = true;
        return;
    }
    if (!pick) return;
    if (page_ == Page::kCredits) {
        page_ = Page::kMain;
        sel_ = first_ = 0;
        dirty_ = true;
        return;
    }
    if (page_ == Page::kLoad) {
        if (sel_ < int(saves_.size())) {
            choice_ = Choice::kLoad;
            choiceSave_ = saves_[size_t(sel_)].first;
        }
        return;
    }
    const auto items = mainItems();
    if (sel_ >= int(items.size())) return;
    switch (items[size_t(sel_)]) {
    case 0:
        choice_ = Choice::kContinue;
        choiceSave_ = saves_.front().first;
        break;
    case 1: choice_ = Choice::kNew; break;
    case 2:
        page_ = Page::kLoad;
        sel_ = first_ = 0;
        dirty_ = true;
        break;
    case 3: choice_ = Choice::kSettings; break;
    case 4:
        page_ = Page::kCredits;
        first_ = 0;
        dirty_ = true;
        break;
    case 5: choice_ = Choice::kQuit; break;
    }
}

TitleMenuVr::Choice TitleMenuVr::take(std::string* save) {
    Choice c = choice_;
    choice_ = Choice::kNone;
    if (save) *save = choiceSave_;
    return c;
}

void TitleMenuVr::redraw() {
    if (!dirty_) return;
    dirty_ = false;
    canvas_.resize(kW, kH);
    canvas_.fill(0, 0, kW, kH, kPaper);
    if (!haveData_) return;  // negro mientras se leen los datos (el juego también arranca a oscuras)
    // Imagen del título (textures\interface\shared\title.dds del jugador), teñida del color de la interfaz como
    // hace el juego con systemcolor, a la izquierda y en el centro de la altura
    if (!title_.empty() && page_ == Page::kMain) {
        const int dw = 512, dh = titleH_ * dw / std::max(1, titleW_), x0 = 60, y0 = (kH - dh) / 2;
        for (int y = 0; y < dh && y0 + y < kH; ++y)
            for (int x = 0; x < dw && x0 + x < kW; ++x) {
                const uint8_t* s = &title_[size_t((y * titleH_ / dh) * titleW_ + (x * titleW_ / dw)) * 4];
                const int a = s[3] * std::max({s[0], s[1], s[2]}) / 255;
                if (!a) continue;
                uint8_t* d = &canvas_.px[size_t((y0 + y) * kW + x0 + x) * 4];
                for (int k = 0; k < 3; ++k) d[k] = uint8_t((kInk[k] * a + d[k] * (255 - a)) / 255);
            }
    }
    auto item = [&](int x, int y, int w, const std::string& text, bool on) {
        if (on) {
            canvas_.fill(x, y, x + w, y + 44, kBox);
            canvas_.fill(x, y, x + w, y + 2, kInk);
            canvas_.fill(x, y + 42, x + w, y + 44, kInk);
            canvas_.fill(x, y, x + 2, y + 44, kInk);
            canvas_.fill(x + w - 2, y, x + w, y + 44, kInk);
        }
        canvas_.text(x + 16, y + 9, upper(vrtext::plain(text)), on ? kInk : kDim, 4);
    };
    if (page_ == Page::kMain) {
        const auto items = mainItems();
        const int x = 680, w = 300, h = 60, y0 = (kH - int(items.size()) * h) / 2;
        for (size_t i = 0; i < items.size(); ++i) item(x, y0 + int(i) * h, w, labels_[items[i]], int(i) == sel_);
    } else if (page_ == Page::kLoad) {
        canvas_.text(60, 40, upper(vrtext::plain(loadTitle_)), kInk, 5);
        canvas_.fill(60, 90, kW - 60, 92, kInk);
        for (int i = 0; i < kVisibleSaves && first_ + i < int(saves_.size()); ++i)
            item(60, 110 + i * 58, kW - 120, saves_[size_t(first_ + i)].second, first_ + i == sel_);
    } else {
        canvas_.text(60, 40, upper(vrtext::plain(labels_[4])), kInk, 5);
        canvas_.fill(60, 90, kW - 60, 92, kInk);
        for (int i = 0; i < kVisibleCredits && first_ + i < int(credits_.size()); ++i)
            canvas_.text(60, 110 + i * 22, upper(vrtext::plain(credits_[size_t(first_ + i)])), kInk, 2);
    }
    if (gl_) panel_.upload(canvas_);
}

void TitleMenuVr::initGl() {
    if (gl_) return;
    panel_.init(kW, kH);
    gl_ = true;
    dirty_ = true;
}

void TitleMenuVr::draw(const float eyeVp[16]) {
    if (!open_ || !gl_ || !anchored_) return;
    redraw();
    // Pantalla de 2,4 m de ancho a 2,5 m, a la altura de los ojos
    const float dist = 2.5f, width = 2.4f, height = width * float(kH) / float(kW);
    const float fx = -std::sin(yaw_), fz = -std::cos(yaw_), rx = -fz, rz = fx;
    const float c[3] = {anchor_[0] + fx * dist, anchor_[1], anchor_[2] + fz * dist};
    const float model[16] = {rx * width, 0, rz * width, 0, 0, height, 0, 0, -fx, 0, -fz, 0, c[0], c[1], c[2], 1};
    float mvp[16];
    for (int col = 0; col < 4; ++col)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += eyeVp[k * 4 + r] * model[col * 4 + k];
            mvp[col * 4 + r] = s;
        }
    panel_.draw(mvp);
}
