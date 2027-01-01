#include "title_menu_vr.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>
#include <utility>

#include "data/esm.h"
#include "world/text_canvas.h"
#include "world/report.h"
#include "world/vertibird_photo.h"
#include "world/cell.h"

namespace {

constexpr int kW = f3::MenuDoc::kW, kH = f3::MenuDoc::kH;
enum Item { kContinue, kNew, kLoad, kImport, kExport, kSettings, kCredits, kQuit, kItems };
constexpr const char* kLabels[kItems] = {"Continue", "New", "Load", "Import", "Export", "Settings", "Credits", "Quit"};
constexpr double kLogoSeconds = 3, kSlideSeconds = 10;

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

double TitleMenuVr::now() const { return clock_ ? clock_() : nowSeconds(); }

void TitleMenuVr::open(std::vector<std::pair<std::string, std::string>> saves, std::vector<f3::StartMenuView::State::Save> details) {
    saves_ = std::move(saves);
    details_ = std::move(details);
    details_.resize(saves_.size());
    shownLogo_ = -1;
    open_ = true;
    inGame_ = false;
    page_ = Page::kLogo;
    logo_ = 0;
    shown_ = false;
    sel_ = first_ = 0;
    anchored_ = deleting_ = false;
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
    againX_ = againY_ = now() + 0.45;
}

void TitleMenuVr::close() {
    open_ = false;
    if (drawing_.valid()) drawing_.wait();
    drawing_ = {};
    photo_ = {}, news_.reset();  // si aún se estaba haciendo, la espera
    screen_.close();
    view_.reset();  // sus texturas y fuentes ya no hacen falta
    haveData_ = false;
}

void TitleMenuVr::setData(const f3::EsmFile& esm, std::shared_ptr<f3::GameData> data) {
    data_ = std::move(data);
    std::vector<std::string> slides;
    if (!inGame_) {
        slides = f3::menuSlides(esm, *data_);
        std::shuffle(slides.begin(), slides.end(), std::minstd_rand(uint32_t(now() * 1000)));  // cada vez, otro orden
    }
    view_ = std::make_shared<f3::StartMenuView>(*data_, slides);
    view_->load();
    screen_.open(data_, slides);
    haveData_ = true;
    dirty_ = true;
    if (newsDue())
        photo_ = std::async(std::launch::async, [d = data_] {
            auto im = std::make_shared<f3::Image>();
            f3::vertibirdPhoto(*d, f3::StartMenuView::kNewsW, f3::StartMenuView::kNewsH, *im);
            return std::shared_ptr<const f3::Image>(im);
        });
}

void TitleMenuVr::closeNews() {
    options_->newsSeen = f3::kNews;
    optionsChanged_ = true;  // se guarda ya: no vuelve a salir
    news_.reset();
    page_ = Page::kMain;
    dirty_ = true;
}

// Credits.txt trae comentarios (líneas con '*') y órdenes entre '<>' (color, letra, posición, imágenes): solo queda el
// texto, con un hueco como mucho entre bloques
void TitleMenuVr::setCredits(std::string text) {
    credits_.clear();
    text += '\n';
    std::string line;
    bool comment = false, tag = false, start = true;
    for (char c : text) {
        if (c == '\r') continue;
        if (c == '\n') {
            if (!comment) {
                if (line.find_first_not_of(" \t") != std::string::npos)
                    for (auto& w : vrtext::wrap(line, 70)) credits_.push_back(w);
                else if (!credits_.empty() && !credits_.back().empty())
                    credits_.push_back("");
            }
            line.clear();
            comment = tag = false;
            start = true;
            continue;
        }
        if (start) comment = c == '*';
        start = false;
        if (c == '<') tag = true;
        else if (c == '>' && tag) tag = false;
        else if (!tag) line += c;
    }
    while (!credits_.empty() && credits_.back().empty()) credits_.pop_back();
}

// Al volver se queda elegida la fila por la que se entró
void TitleMenuVr::backToMain() {
    const int from = page_ == Page::kLoad ? kLoad : kCredits;
    const auto items = mainItems();
    page_ = Page::kMain;
    sel_ = std::max(0, int(std::find(items.begin(), items.end(), from) - items.begin()));
    first_ = 0;
}

void TitleMenuVr::confirm(bool yes) {
    if (deleting_) {
        // De vuelta a la lista, en la que se iba a borrar o en la que ha quedado en su sitio
        deleting_ = false;
        const size_t at = size_t(mainSel_);
        if (yes && at < saves_.size() && remove_ && remove_(saves_[at].first)) {
            saves_.erase(saves_.begin() + long(at));
            details_.erase(details_.begin() + long(at));
        }
        page_ = Page::kLoad;
        const int rows = f3::StartMenuView::kLoadRows;
        sel_ = std::clamp(mainSel_, 0, std::max(0, int(saves_.size()) - 1));
        first_ = std::clamp(sel_ - rows + 1, 0, std::max(0, int(saves_.size()) - rows));
        if (saves_.empty()) backToMain();
        dirty_ = true;
        return;
    }
    if (telling_[0].empty() && yes) choice_ = Choice::kUpdate;
    telling_[0].clear();
    page_ = Page::kMain;
    sel_ = std::min(mainSel_, int(mainItems().size()) - 1), first_ = 0;
    dirty_ = true;
}

void TitleMenuVr::tell(const std::string& warning, const std::string& more) {
    if (!inGame_) told_[0] = warning, told_[1] = more;
}

void TitleMenuVr::setList(std::vector<std::pair<std::string, std::string>> saves, std::vector<f3::StartMenuView::State::Save> details) {
    if (page_ != Page::kLogo && page_ != Page::kMain) backToMain();
    deleting_ = false;
    saves_ = std::move(saves), details_ = std::move(details);
    sel_ = first_ = 0;
    dirty_ = true;
}

std::vector<int> TitleMenuVr::mainItems() const {
    std::vector<int> out;
    for (int i = 0; i < kItems; ++i) {
        if ((i == kContinue || i == kLoad || i == kExport) && saves_.empty()) continue;
        if (i == kCredits && credits_.empty()) continue;
        out.push_back(i);
    }
    return out;
}

std::vector<std::string> TitleMenuVr::categories() const {
    std::vector<std::string> out;
    for (int i = 0; i < int(f3::OptionsPage::kCount); ++i) out.push_back(f3::optionsPageName(f3::OptionsPage(i)));
    if (!inGame_) out.push_back("Data");  // la pantalla 2D donde se elige la carpeta Data: hay que salir de las gafas
    if (!inGame_) out.push_back("Update");  // solo en el título: al instalarse se cierra la app
    out.push_back(f3::kReportLabel);  // siempre el último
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
    if (goBack) play("UIMenuCancel");
    else if (pick || reset) play("UIMenuOK");
    else if (moveY) play("UIMenuFocus");
    if (page_ == Page::kSettings) {
        const int n = int(categories().size());
        if (moveY) category_ = (category_ + (moveY < 0 ? 1 : n - 1)) % n;
        if (goBack) {
            if (inGame_) choice_ = Choice::kClosed;
            else page_ = Page::kMain;
        } else if (pick) {
            if (category_ == n - 1) choice_ = Choice::kReport;
            else if (category_ >= int(f3::OptionsPage::kCount)) choice_ = category_ == int(f3::OptionsPage::kCount) ? Choice::kSettings : Choice::kUpdate;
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
        option_ = 0;  // al restablecer Performance desaparecen las tres filas de Custom
        optionsChanged_ = true;
        return;
    }
    // A pasa al valor siguiente, como al pulsar encima; las barras solo se mueven con el stick
    const int dir = moveX ? moveX : pick && !rows[size_t(option_)].meter ? 1 : 0;
    if (dir && f3::changeOption(*options_, p, option_, dir)) {
        optionsChanged_ = true;
        if (moveX) play("UIMenuPrevNext");
    }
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
    // Lo pulsado con el puntero cuenta como su botón, una vez
    const bool tap = std::exchange(pointPick_, false), leave = std::exchange(pointBack_, false), other = std::exchange(pointMore_, false);
    if (!haveData_) return;  // hasta tener los rótulos de la copia del jugador no se elige nada
    const double now = this->now();
    if (gl_) redraw(), screen_.frame(now, sound_);
    if (!shown_) pageTime_ = now;  // el tiempo cuenta desde que se ve el primer rótulo
    if (page_ == Page::kLogo) {
        const bool skip = select && !selLatched_;
        selLatched_ = select;
        if (skip || now - pageTime_ > kLogoSeconds) {
            if (skip || ++logo_ >= f3::StartMenuView::kLogos) page_ = Page::kMain;
            pageTime_ = now;
            dirty_ = true;
            if (page_ == Page::kMain) screen_.startSlides();
        }
        return;
    }
    // Sin el lector de microfichas en los datos, la ilustración va dentro del propio menú y cambia sola
    if (now - pageTime_ > kSlideSeconds && !inGame_ && screen_.loaded() && !screen_.hasSlides()) {
        ++slide_;
        pageTime_ = now;
        dirty_ = true;
    }
    if (page_ == Page::kSettings || page_ == Page::kOptions) {
        const bool pick = (select && !selLatched_) || tap, goBack = (back && !backLatched_) || leave, reset = (more && !moreLatched_) || other;
        selLatched_ = select, backLatched_ = back, moreLatched_ = more;
        // En diagonal manda el eje que más se empuja
        const bool side = std::fabs(stickX) > std::fabs(stickY);
        const int x = step(heldX_, againX_, side ? stickX : 0, now), y = step(heldY_, againY_, side ? 0 : stickY, now);
        stickLatched_ = heldY_ != 0;
        updateSettings(x, y, pick, goBack, reset);
        return;
    }
    // Las novedades, antes que ningún otro aviso y en cuanto esté la foto
    if (page_ == Page::kMain && shownPage_ == Page::kMain && newsDue() && photo_.valid() && photo_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        news_ = photo_.get();
        page_ = Page::kNews;
        play("UIMenuOK");
        dirty_ = true;
    }
    if (page_ == Page::kNews) {
        // Lo que se pulse antes de verla era para el menú
        const bool shut = shownPage_ == Page::kNews && ((select && !selLatched_) || (back && !backLatched_) || tap);
        selLatched_ = select, backLatched_ = back, moreLatched_ = more, stickLatched_ = true;
        if (shut) play("UIMenuOK"), closeNews();
        return;
    }
    if (page_ == Page::kMain && (!offer_.empty() || !told_[0].empty()) && shownPage_ == Page::kMain) {
        if (!told_[0].empty()) {
            for (int i = 0; i < 2; ++i) telling_[i] = std::move(told_[i]), told_[i].clear();
        } else {
            newVersion_ = std::move(offer_);
            offer_.clear();
        }
        page_ = Page::kConfirm;
        mainSel_ = sel_, sel_ = first_ = 0;
        selLatched_ = backLatched_ = stickLatched_ = true;  // lo que se estuviera pulsando era para el menú
        play("UIMenuOK");
        dirty_ = true;
        return;
    }
    const int count = page_ == Page::kConfirm ? (telling_[0].empty() || deleting_ || starting_ ? 2 : 1) : page_ == Page::kMain ? int(mainItems().size()) : page_ == Page::kLoad ? int(saves_.size()) : 0;
    const bool up = stickY > 0.6f, down = stickY < -0.6f;
    if ((up || down) && !stickLatched_) {
        if (page_ == Page::kCredits) {
            first_ = std::clamp(first_ + (down ? 4 : -4), 0, std::max(0, int(credits_.size()) - f3::StartMenuView::kCreditRows));
        } else if (count > 0) {
            sel_ = (sel_ + (down ? 1 : count - 1)) % count;
            const int rows = page_ == Page::kLoad ? f3::StartMenuView::kLoadRows : f3::StartMenuView::kRows;
            if (sel_ < first_) first_ = sel_;
            if (sel_ >= first_ + rows) first_ = sel_ - rows + 1;
            play("UIMenuFocus");
        }
        dirty_ = true;
    }
    stickLatched_ = up || down;
    const bool pick = (select && !selLatched_) || tap, goBack = (back && !backLatched_) || leave, extra = (more && !moreLatched_) || other;
    selLatched_ = select;
    backLatched_ = back;
    moreLatched_ = more;
    if (extra && page_ == Page::kLoad && remove_ && sel_ < int(saves_.size())) {
        play("UIMenuOK");
        deleting_ = true;
        page_ = Page::kConfirm;
        mainSel_ = sel_, sel_ = 1, first_ = 0;  // en «No»
        dirty_ = true;
        return;
    }
    if (goBack && page_ != Page::kMain) {
        play("UIMenuCancel");
        if (starting_) starting_ = false, page_ = Page::kMain, sel_ = mainSel_, first_ = 0;
        else if (page_ == Page::kConfirm) confirm(false);
        else backToMain();
        dirty_ = true;
        return;
    }
    if (!pick) return;
    play("UIMenuOK");
    if (starting_) {
        starting_ = false;
        choice_ = sel_ ? Choice::kNewOutside : Choice::kNew;
        page_ = Page::kMain, sel_ = mainSel_, first_ = 0;
        dirty_ = true;
        return;
    }
    if (page_ == Page::kConfirm) return confirm(sel_ == 0);
    if (page_ == Page::kCredits) {
        backToMain();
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
    case kContinue:
        choice_ = Choice::kContinue;
        choiceSave_ = saves_.front().first;
        break;
    case kNew:
        starting_ = true;
        page_ = Page::kConfirm;
        mainSel_ = sel_, sel_ = first_ = 0;
        dirty_ = true;
        break;
    case kImport: choice_ = Choice::kImport; break;
    case kExport: choice_ = Choice::kExport; break;
    case kLoad:
        page_ = Page::kLoad;
        sel_ = first_ = 0;
        dirty_ = true;
        break;
    case kSettings:
        page_ = Page::kSettings;
        category_ = 0;
        moreLatched_ = true;
        dirty_ = true;
        break;
    case kCredits:
        page_ = Page::kCredits;
        first_ = 0;
        dirty_ = true;
        break;
    case kQuit: choice_ = Choice::kQuit; break;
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
        // Entre rótulos y al entrar en el menú, el fundido de la pantalla de carga; de una página a otra, el del menú;
        // al moverse por una lista, nada
        const bool logo = drawnPage_ == Page::kLogo || shownPage_ == Page::kLogo;
        const float fade = inGame_ && !shown_ ? 0.0f : logo && (drawnPage_ != shownPage_ || drawnLogo_ != shownLogo_) ? screen_.menuFade()
            : drawnPage_ != shownPage_ ? view_->fadeSeconds() : 0.0f;
        screen_.show(drawing_.get(), fade, now());
        hits_ = view_->hits();
        shownPage_ = drawnPage_, shownLogo_ = drawnLogo_;
        shown_ = true;
    }
    if (!dirty_ || !haveData_ || (page_ != Page::kLogo && !screen_.loaded())) return;
    dirty_ = false;
    drawnPage_ = page_, drawnLogo_ = logo_;
    f3::StartMenuView::State s;
    s.page = page_;
    s.logo = logo_, s.slide = slide_, s.selected = sel_, s.first = first_;
    const bool settings = page_ == Page::kSettings || page_ == Page::kOptions;
    s.plain = inGame_;
    s.overlay = screen_.hasSlides();
    if (settings) {
        s.categories = categories();
        s.category = category_;
        if (page_ == Page::kOptions) s.options = f3::optionRows(*options_, f3::OptionsPage(category_)), s.selected = option_;
        if (page_ == Page::kOptions && pointing_) {
            const int n = int(s.options.size()), rows = f3::StartMenuView::kRows;
            s.optionFirst = kept_.place(std::to_string(category_), option_, rows, n, dragged_, std::max(0, option_ - rows + 1));
        }
    }
    if (settings && !inGame_)
        for (int i : mainItems()) {
            if (i == kSettings) s.settingsItem = int(s.items.size());
            s.items.push_back(kLabels[i]);
        }
    if (page_ == Page::kMain)
        for (int i : mainItems()) s.items.push_back(kLabels[i]);
    else if (page_ == Page::kLoad) {
        s.saves = details_;
        for (int i : mainItems()) {
            if (i == kLoad) s.loadItem = int(s.items.size());
            s.items.push_back(kLabels[i]);
        }
    }
    else if (page_ == Page::kCredits)
        s.items = credits_;
    else if (page_ == Page::kNews)
        s.picture = news_, s.greet = options_ && options_->newsSeen < f3::kNewsGreeted && f3::newsGreets(std::time(nullptr));
    else if (page_ == Page::kConfirm && starting_) {
        s.warning = "Play it from the day you were born, or skip it and read what happened.";
        s.question = "Do you want to start in Vault 101?";
        s.items = {"Play it", "Skip it"};
    }
    else if (page_ == Page::kConfirm && deleting_) {
        const auto& d = details_[size_t(mainSel_)];
        s.warning = d.place + ", " + d.when;
        s.question = "Delete this saved game?";
        s.items = {"Yes", "No"};
    }
    else if (page_ == Page::kConfirm && !telling_[0].empty()) {
        s.warning = telling_[0], s.question = telling_[1];
        s.items = {"OK"};
    }
    else if (page_ == Page::kConfirm) {
        s.warning = "Attention, Vault Dweller! F3Quest " + newVersion_ + " is now available.";
        s.question = "Update before returning to the Wasteland?";
        s.items = {"Yes", "No"};
    }
    drawing_ = std::async(std::launch::async, [v = view_, d = data_, s, picture = picture_, save = page_ == Page::kLoad && sel_ < int(saves_.size()) ? saves_[size_t(sel_)].first : std::string()]() mutable {
        if (picture && !save.empty()) s.picture = picture(save);
        std::vector<uint8_t> px;
        v->render(s, px);
        return px;
    });
}

void TitleMenuVr::initGl() {
    if (gl_) return;
    gl_ = true;
    dirty_ = true;
}

f3::TextPanel TitleMenuVr::panel() const {
    const f3::TextPanel p = f3::TextPanel::upright(yaw_, kWidth, kWidth * float(kH) / float(kW), kDist, 0);
    return options_ ? options_->menuLook().fit(p) : p;
}

void TitleMenuVr::draw(const float eyeVp[16]) {
    if (!open_ || !gl_ || !anchored_ || !shown_) return;
    float model[16];
    this->model(model);
    float mvp[16];
    for (int col = 0; col < 4; ++col)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += eyeVp[k * 4 + r] * model[col * 4 + k];
            mvp[col * 4 + r] = s;
        }
    screen_.draw(mvp);
}

// Pantalla de 2,4 m de ancho a 2,5 m, a la altura de los ojos; más cerca, más pequeña
void TitleMenuVr::model(float m[16]) const {
    const f3::TextPanel at = panel();  // con el tamaño y la distancia de los ajustes
    const float dist = inGame_ ? std::min(dist_, at.dist) : at.dist, width = 2 * at.halfW * dist, height = width * float(kH) / float(kW);
    const float fx = -std::sin(yaw_), fz = -std::cos(yaw_), rx = -fz, rz = fx;
    const float c[3] = {anchor_[0] + fx * dist, anchor_[1], anchor_[2] + fz * dist};
    const float model[16] = {rx * width, 0, rz * width, 0, 0, height, 0, 0, -fx, 0, -fz, 0, c[0], c[1], c[2], 1};
    std::memcpy(m, model, sizeof model);
}

bool TitleMenuVr::pointPanel(f3::MenuPointer::Panel& p) const {
    if (!open_ || !gl_ || !anchored_ || !shown_ || !haveData_ || page_ == Page::kLogo || shownPage_ == Page::kLogo) return false;
    model(model_);
    p.id = this, p.model = model_, p.hits = &hits_;
    p.busy = shownPage_ != page_ || pointPick_ || pointBack_ || pointMore_;
    return true;
}

void TitleMenuVr::point(const f3::MenuPointer::Out& o) {
    using Hit = f3::MenuHit;
    if (!open_ || shownPage_ != page_) return;
    pointing_ = true;
    int& at = page_ == Page::kSettings ? category_ : page_ == Page::kOptions ? option_ : sel_;
    const int n = page_ == Page::kSettings ? int(categories().size()) : page_ == Page::kOptions ? int(f3::optionRows(*options_, f3::OptionsPage(category_)).size())
                : page_ == Page::kMain ? int(mainItems().size()) : page_ == Page::kLoad ? int(saves_.size()) : page_ == Page::kConfirm ? 2 : 0;
    const auto select = [&](int i) {
        if (i < 0 || i >= n || i == at) return;
        at = i, dirty_ = true;
        play("UIMenuFocus");
    };
    if (o.settled >= 0) select(o.settled);
    if (o.scroll && page_ == Page::kCredits) {
        first_ = std::clamp(first_ + o.scroll, 0, std::max(0, int(credits_.size()) - f3::StartMenuView::kCreditRows)), dirty_ = true;
    } else if (o.scroll && n > 0) {
        if (page_ == Page::kLoad) first_ = std::clamp(first_ + o.scroll, 0, std::max(0, n - f3::StartMenuView::kLoadRows));
        dragged_ += o.scroll;
        at = std::clamp(at + o.scroll, 0, n - 1), dirty_ = true;
        if (page_ == Page::kLoad) at = std::clamp(at, first_, first_ + f3::StartMenuView::kLoadRows - 1);
    }
    if (!o.click) return;
    switch (o.hit.kind) {
    case Hit::kRow: select(o.hit.index), pointPick_ = true; break;
    case Hit::kText: pointPick_ = true; break;
    case Hit::kLess:
    case Hit::kMore: select(o.hit.index), updateSettings(o.hit.kind == Hit::kMore ? 1 : -1, 0, false, false, false); break;
    case Hit::kTab:  // otro apartado, sin volver atrás
        if (o.hit.index >= int(f3::OptionsPage::kCount)) page_ = Page::kSettings;
        category_ = o.hit.index, option_ = 0, dirty_ = true;
        play("UIMenuOK");
        break;
    case Hit::kButton: (o.hit.index == 5 ? pointBack_ : pointMore_) = true; break;
    default: break;
    }
}
