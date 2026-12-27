#include "load_screen_vr.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>

#include "data/dds.h"
#include "world/cell.h"

namespace {

constexpr int kW = f3::MenuDoc::kW, kH = f3::MenuDoc::kH;
constexpr float kDist = 2.5f, kWidth = 2.4f;  // metros: el panel del menú de inicio (title_menu_vr.h)

f3::Image readImage(const f3::GameData& data, const std::string& path) {
    std::vector<uint8_t> b;
    f3::Image im;
    if (!data.read("textures\\" + path, b) || !f3::decodeDds(b.data(), b.size(), im, 1024)) im = f3::Image{};
    return im;
}

template <class T>
bool done(const std::future<T>& f) {
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

}  // namespace

double LoadScreenVr::now() const {
    return clock_ ? clock_() : std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void LoadScreenVr::setData(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data) {
    if (data_) return;
    data_ = std::move(data);
    kitLoading_ = std::async(std::launch::async, [esm = std::move(esm), d = data_] {
        auto k = std::make_shared<Kit>();
        k->cards.load(*esm, *d);
        if (k->slides.load(*d))
            for (const std::string& t : k->slides.textures()) k->slideImages.push_back(readImage(*d, t));
        if (k->wheel.load(*d))
            for (const std::string& t : k->wheel.textures()) k->wheelImages.push_back(readImage(*d, t));
        k->view = std::make_shared<f3::LoadView>(*d);
        if (!k->view->load()) k->view.reset();
        // El XML quita el color de interfaz a las ilustraciones; a la rueda, no
        if (k->view)
            for (f3::Image& i : k->wheelImages)
                for (size_t p = 0; p < i.rgba.size(); ++p)
                    if (p % 4 != 3) i.rgba[p] = uint8_t(float(i.rgba[p]) * k->view->color()[p % 4] / 255);
        return k;
    });
}

void LoadScreenVr::open(Kind kind, uint32_t place, bool onlyPlace) {
    if (open_) return;
    ++turn_;
    open_ = true;
    begun_ = visible_ = running_ = hasPlayer_ = anchored_ = dirtyText_ = false;
    kind_ = kind, place_ = place, onlyPlace_ = onlyPlace;
    cards_.clear();
    show_ = {};
    slotCard_[0] = slotCard_[1] = -1;
    heard_ = -1;
    openedAt_ = lastUpdate_ = now();
    worst_ = 0;
}

void LoadScreenVr::close() {
    if (!open_) return;
    open_ = false;
    // Las ilustraciones, fuera; lo de siempre se queda para la próxima carga. No se espera a los otros hilos: lo que
    // traigan se tira al llegar (turn_)
    for (unsigned* t : {&slotTex_[0], &slotTex_[1], &canvas_}) screen_.drop(*t);
}

void LoadScreenVr::setPlayer(f3::LoadPlayer p) {
    player_ = std::move(p);
    hasPlayer_ = dirtyText_ = true;
    order_.resize(player_.counters.size());
    std::iota(order_.begin(), order_.end(), 0);
    std::shuffle(order_.begin(), order_.end(), rng_);
}

void LoadScreenVr::placeAt(const float pos[3], float yaw) {
    std::copy(pos, pos + 3, anchor_);
    yaw_ = yaw;
    anchored_ = true;
}

bool LoadScreenVr::uploadKit(bool slides) {
    if (!kit_) {
        if (!done(kitLoading_)) return false;
        kit_ = kitLoading_.get();
    }
    for (auto [images, textures] : {std::pair{&kit_->wheelImages, &wheelTex_}, std::pair{&kit_->slideImages, &slideTex_}}) {
        if (textures->size() < images->size()) {
            f3::Image& i = (*images)[textures->size()];
            textures->push_back(i.rgba.empty() ? 0 : screen_.texture(0, i.width, i.height, i.rgba.data()));
            i = {};
            return false;
        }
        // La carga que solo enseña la rueda no espera a lo demás
        if (!slides) return true;
    }
    return true;
}

void LoadScreenVr::askImage(int card, int slot) {
    if (reading_.valid() || card < 0 || slotCard_[slot] == card) return;
    reading_ = std::async(std::launch::async, [d = data_, path = cards_[size_t(card)].icon, turn = turn_, card, slot] {
        return Read{turn, card, slot, readImage(*d, path)};
    });
}

void LoadScreenVr::pollImage() {
    if (!done(reading_)) return;
    const Read r = reading_.get();
    if (r.turn != turn_ || !open_) return;
    if (!r.image.rgba.empty()) slotTex_[r.slot] = screen_.texture(slotTex_[r.slot], r.image.width, r.image.height, r.image.rgba.data());
    slotCard_[r.slot] = r.card;  // si no se puede leer se queda la que hubiera
}

void LoadScreenVr::pollPaint() {
    if (done(painting_)) {
        const Painted p = painting_.get();
        if (p.turn == turn_ && open_) canvas_ = screen_.texture(canvas_, kW, kH, p.px.data());
    }
    if (!dirtyText_ || painting_.valid() || !kit_->view) return;
    dirtyText_ = false;
    painting_ = std::async(std::launch::async, [v = kit_->view, turn = turn_, has = hasPlayer_, p = player_, order = order_, stats = show_.stats(),
                                                text = show_.text() >= 0, c = show_.text() >= 0 ? cards_[size_t(show_.text())] : f3::LoadCard{}] {
        f3::LoadView::State s;
        s.card = text ? &c : nullptr;
        s.player = has ? &p : nullptr;
        s.stats = stats;
        s.order = order;
        Painted out;
        out.turn = turn;
        v->render(s, out.px);
        return out;
    });
}

void LoadScreenVr::begin() {
    begun_ = true;
    if (kind_ == Kind::kInterior) return;
    cards_ = kit_->cards.pick(place_, kind_ == Kind::kNewGame, onlyPlace_, rng_);
    dirtyText_ = true;
}

void LoadScreenVr::update(const XrPosef& head) {
    if (!gl_) return;
    const double t = now();
    if (!open_) {
        // Entre carga y carga se sube lo de siempre y se recoge lo que quedara a medias
        if (data_) screen_.init(kW, kH), uploadKit(true);
        if (done(reading_)) reading_.get();
        if (done(painting_)) painting_.get();
        return;
    }
    worst_ = std::max(worst_, t - lastUpdate_);
    lastUpdate_ = t;
    if (!anchored_) {
        // Delante de donde se mira al abrir, a la altura de los ojos
        const XrQuaternionf& q = head.orientation;
        const float at[3] = {head.position.x, head.position.y, head.position.z};
        placeAt(at, std::atan2(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y)));
    }
    if (!data_) return;
    screen_.init(kW, kH);
    if (!uploadKit(kind_ != Kind::kInterior)) return;
    if (!begun_) begin();
    if (kind_ != Kind::kInterior) {
        pollImage();
        pollPaint();
        if (!visible_) {
            askImage(0, 0);
            if (slotCard_[0] != 0 || (kit_->view && !canvas_)) return;  // sale entera, o no sale
        }
    }
    if (!visible_) visible_ = true, shownAt_ = t;
    if (kind_ != Kind::kInterior && kit_->slides.ready()) {
        // La primera ilustración entra al acabar el fundido
        const float fade = kit_->view ? kit_->view->fadeSeconds() : 0;
        if (!running_ && t - shownAt_ >= fade) running_ = true, show_.start(int(cards_.size()), t);
        if (running_) {
            const auto was = show_.move();
            const float before = show_.time(t);
            if (show_.update(t, kit_->slides, show_.next() >= 0 && slotCard_[show_.nextSlot()] == show_.next())) dirtyText_ = true;
            if (show_.move() != was || show_.time(t) < before) heard_ = -1;
            askImage(show_.next(), show_.nextSlot());
            const float at = show_.time(t);
            if (show_.move() != f3::MenuSlides::kEnter)  // al entrar, el original no suena
                for (const auto& s : kit_->slides.sounds(show_.move()))
                    if (s.first > heard_ && s.first <= at && sound_) sound_(s.second);
            heard_ = at;
        }
    }
    compose(t);
}

void LoadScreenVr::compose(double t) {
    screen_.begin();
    const bool slides = kind_ != Kind::kInterior && kit_->slides.ready();
    if (slides) {
        kit_->slides.at(show_.move(), running_ ? show_.time(t) : 0.0f, float(kW), float(kH), layers_);
        for (const auto& l : layers_)
            screen_.layer(l, l.texture == f3::MenuSlides::kCurrent ? slotTex_[0] : l.texture == f3::MenuSlides::kIncoming ? slotTex_[1] : slideTex_[size_t(l.texture)]);
    }
    if (kit_->wheel.ready()) {
        const float fallback[3] = {float(kW) / 2, float(kH) * 0.85f, 1};
        const float* w = kit_->view ? kit_->view->wheel() : fallback;
        kit_->wheel.at(float(t - shownAt_), w[0], w[1], w[2], wheelLayers_);
        for (const auto& l : wheelLayers_) screen_.layer(l, wheelTex_[size_t(l.texture)]);
    }
    if (kind_ != Kind::kInterior && canvas_) {
        screen_.menu(0, canvas_, 1);
        // El fundido de entrada, desde negro (en el original, desde el último fotograma del mundo)
        const float a = 1 - std::clamp(float((t - shownAt_) / std::max(0.001f, kit_->view->fadeSeconds())), 0.0f, 1.0f);
        if (a > 0) {
            const uint8_t black[4] = {0, 0, 0, uint8_t(std::lround(a * 255))};
            dark_ = screen_.texture(dark_, 1, 1, black);
            f3::MenuSlides::Layer l;
            const float w = float(kW), h = float(kH);
            l.verts = {0, 0, 0, 0, w, 0, 1, 0, w, h, 1, 1, 0, 0, 0, 0, w, h, 1, 1, 0, h, 0, 1};
            screen_.layer(l, dark_);
        }
    }
    screen_.end();
}

void LoadScreenVr::draw(const float eyeVp[16]) const {
    if (!open_ || !visible_ || !anchored_) return;
    const float dist = kDist * look_.distance, width = kWidth * look_.sizeFor(kWidth / 2 / kDist);
    const float height = width * float(kH) / float(kW), fx = -std::sin(yaw_), fz = -std::cos(yaw_);
    const float model[16] = {-fz * width, 0, fx * width, 0, 0, height, 0, 0, -fx, 0, -fz, 0, anchor_[0] + fx * dist, anchor_[1], anchor_[2] + fz * dist, 1};
    float mvp[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            mvp[c * 4 + r] = 0;
            for (int k = 0; k < 4; ++k) mvp[c * 4 + r] += eyeVp[k * 4 + r] * model[c * 4 + k];
        }
    screen_.draw(mvp);
}
