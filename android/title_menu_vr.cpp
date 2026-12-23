#include "title_menu_vr.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "data/esm.h"
#include "world/cell.h"

namespace {

constexpr int kW = f3::MenuDoc::kW, kH = f3::MenuDoc::kH;
constexpr const char* kLabels[6] = {"Continue", "New", "Load", "Settings", "Credits", "Quit"};
constexpr double kLogoSeconds = 3, kSlideSeconds = 10;

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

void TitleMenuVr::open(std::vector<std::pair<std::string, std::string>> saves) {
    saves_ = std::move(saves);
    open_ = true;
    inGame_ = false;
    page_ = Page::kLogo;
    logo_ = 0;
    shown_ = false;
    sel_ = first_ = 0;
    anchored_ = false;
    selLatched_ = backLatched_ = moreLatched_ = true;
    choice_ = Choice::kNone;
    dirty_ = true;
}

void TitleMenuVr::openSettings() {
    open({});
    inGame_ = true;
    page_ = Page::kSettings;
    category_ = option_ = 0;
    heldX_ = heldY_ = 1;  // el stick con el que se llegó aquí no cuenta hasta soltarlo
    againX_ = againY_ = nowSeconds() + 0.45;
}

void TitleMenuVr::close() {
    open_ = false;
    if (drawing_.valid()) drawing_.wait();
    view_.reset();  // sus texturas y fuentes ya no hacen falta
    haveData_ = false;
}

void TitleMenuVr::setData(const f3::EsmFile& esm, std::shared_ptr<f3::GameData> data) {
    data_ = std::move(data);
    view_ = std::make_shared<f3::StartMenuView>(*data_, inGame_ ? std::vector<std::string>{} : f3::menuSlides(esm, *data_));
    view_->load();
    haveData_ = true;
    dirty_ = true;
}

void TitleMenuVr::setCredits(std::string text) {
    credits_.clear();
    std::string line;
    for (char c : text) {
        if (c == '\r') continue;
        if (c == '\n') {
            for (auto& w : vrtext::wrap(line, 70)) credits_.push_back(w);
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

std::vector<std::string> TitleMenuVr::categories() const {
    std::vector<std::string> out;
    for (int i = 0; i < int(f3::OptionsPage::kCount); ++i) out.push_back(f3::optionsPageName(f3::OptionsPage(i)));
    if (!inGame_) out.push_back("Data");  // la pantalla 2D donde se elige la carpeta Data: hay que salir de las gafas
    if (!inGame_) out.push_back("Update");  // solo en el título: al instalarse se cierra la app
    return out;
}

int TitleMenuVr::step(int& held, double& again, float v, double now) {
    const int dir = v > 0.6f ? 1 : v < -0.6f ? -1 : 0;
    const bool fresh = dir != held;
    held = dir;
    if (!dir || (!fresh && now < again)) return 0;
    again = now + (fresh ? 0.45 : 0.12);
    return dir;
}

void TitleMenuVr::updateSettings(int moveX, int moveY, bool pick, bool goBack, bool reset) {
    if (moveX || moveY || pick || goBack || reset) dirty_ = true;
    if (page_ == Page::kSettings) {
        const int n = int(categories().size());
        if (moveY) category_ = (category_ + (moveY < 0 ? 1 : n - 1)) % n;
        if (goBack) {
            if (inGame_) choice_ = Choice::kClosed;
            else page_ = Page::kMain;
        } else if (pick) {
            if (category_ >= int(f3::OptionsPage::kCount)) choice_ = category_ == int(f3::OptionsPage::kCount) ? Choice::kSettings : Choice::kUpdate;
            else page_ = Page::kOptions, option_ = 0;
        }
        return;
    }
    const auto p = f3::OptionsPage(category_);
    const std::vector<f3::OptionRow> rows = f3::optionRows(*options_, p);
    const int n = int(rows.size());
    if (moveY) option_ = (option_ + (moveY < 0 ? 1 : n - 1)) % n;
    if (goBack) {
        page_ = Page::kSettings;
        return;
    }
    if (reset) {
        f3::resetOptions(*options_, p);
        optionsChanged_ = true;
    }
    // A pasa al valor siguiente, como al pulsar encima; las barras solo se mueven con el stick
    const int dir = moveX ? moveX : pick && !rows[size_t(option_)].meter ? 1 : 0;
    if (dir && f3::changeOption(*options_, p, option_, dir)) optionsChanged_ = true;
}

void TitleMenuVr::update(const XrPosef& head, float stickX, float stickY, bool select, bool back, bool more) {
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
    const double now = nowSeconds();
    if (!shown_) pageTime_ = now;  // el tiempo cuenta desde que se ve el primer rótulo
    if (page_ == Page::kLogo) {
        const bool skip = select && !selLatched_;
        selLatched_ = select;
        if (skip || now - pageTime_ > kLogoSeconds) {
            if (skip || ++logo_ >= f3::StartMenuView::kLogos) page_ = Page::kMain;
            pageTime_ = now;
            dirty_ = true;
        }
        return;
    }
    if (now - pageTime_ > kSlideSeconds && !inGame_) {
        ++slide_;
        pageTime_ = now;
        dirty_ = true;
    }
    if (page_ == Page::kSettings || page_ == Page::kOptions) {
        const bool pick = select && !selLatched_, goBack = back && !backLatched_, reset = more && !moreLatched_;
        selLatched_ = select, backLatched_ = back, moreLatched_ = more;
        // En diagonal manda el eje que más se empuja
        const bool side = std::fabs(stickX) > std::fabs(stickY);
        const int x = step(heldX_, againX_, side ? stickX : 0, now), y = step(heldY_, againY_, side ? 0 : stickY, now);
        stickLatched_ = heldY_ != 0;
        updateSettings(x, y, pick, goBack, reset);
        return;
    }
    const int count = page_ == Page::kMain ? int(mainItems().size()) : page_ == Page::kLoad ? int(saves_.size()) : 0;
    const bool up = stickY > 0.6f, down = stickY < -0.6f;
    if ((up || down) && !stickLatched_) {
        if (page_ == Page::kCredits) {
            first_ = std::clamp(first_ + (down ? 4 : -4), 0, std::max(0, int(credits_.size()) - f3::StartMenuView::kCreditRows));
        } else if (count > 0) {
            sel_ = (sel_ + (down ? 1 : count - 1)) % count;
            if (sel_ < first_) first_ = sel_;
            if (sel_ >= first_ + f3::StartMenuView::kRows) first_ = sel_ - f3::StartMenuView::kRows + 1;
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
    case 3:
        page_ = Page::kSettings;
        category_ = 0;
        moreLatched_ = true;
        dirty_ = true;
        break;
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
    if (drawing_.valid()) {
        if (drawing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        canvas_.w = kW, canvas_.h = kH;
        canvas_.px = drawing_.get();
        panel_.upload(canvas_);
        shown_ = true;
    }
    if (!dirty_ || !haveData_) return;
    dirty_ = false;
    f3::StartMenuView::State s;
    s.page = page_;
    s.logo = logo_, s.slide = slide_, s.selected = sel_, s.first = first_;
    const bool settings = page_ == Page::kSettings || page_ == Page::kOptions;
    s.plain = inGame_;
    if (settings) {
        s.categories = categories();
        s.category = category_;
        if (page_ == Page::kOptions) s.options = f3::optionRows(*options_, f3::OptionsPage(category_)), s.selected = option_;
    }
    if (settings && !inGame_)
        for (int i : mainItems()) {
            if (i == 3) s.settingsItem = int(s.items.size());
            s.items.push_back(kLabels[i]);
        }
    if (page_ == Page::kMain)
        for (int i : mainItems()) s.items.push_back(kLabels[i]);
    else if (page_ == Page::kLoad)
        for (const auto& e : saves_) s.items.push_back(e.second);
    else if (page_ == Page::kCredits)
        s.items = credits_;
    drawing_ = std::async(std::launch::async, [v = view_, d = data_, s]() {
        std::vector<uint8_t> px;
        v->render(s, px);
        return px;
    });
}

void TitleMenuVr::initGl() {
    if (gl_) return;
    panel_.init(kW, kH);
    gl_ = true;
    dirty_ = true;
}

f3::TextPanel TitleMenuVr::panel() const {
    return f3::TextPanel::upright(yaw_, kWidth, kWidth * float(kH) / float(kW), kDist, 0);
}

void TitleMenuVr::draw(const float eyeVp[16]) {
    if (!open_ || !gl_ || !anchored_) return;
    redraw();
    if (!shown_) return;
    // Pantalla de 2,4 m de ancho a 2,5 m, a la altura de los ojos; más cerca, más pequeña
    const float dist = inGame_ ? dist_ : kDist, width = kWidth * dist / kDist, height = width * float(kH) / float(kW);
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
