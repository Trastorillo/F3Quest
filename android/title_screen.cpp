#include "title_screen.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "world/cell.h"
#include "world/menu_tiles.h"

namespace {

constexpr int kW = f3::MenuDoc::kW, kH = f3::MenuDoc::kH;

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

void TitleScreen::open(std::shared_ptr<const f3::GameData> data, std::vector<std::string> slides) {
    data_ = std::move(data);
    files_ = std::move(slides);
    file_ = 0;
    if (files_.empty()) {
        loaded_ = true;
        return;
    }
    loading_ = std::async(std::launch::async, [d = data_, first = files_[0]]() {
        Loaded l;
        f3::MenuDoc loading(*d);
        if (loading.load("loading_menu.xml"))
            if (const float s = loading.number(loading.find("LoadingMenu"), "menufade"); s > 0) l.menuFade = s;
        auto s = std::make_shared<f3::MenuSlides>();
        if (!s->load(*d)) return l;
        for (const std::string& t : s->textures()) l.images.push_back(readImage(*d, t));
        l.first = readImage(*d, first);
        if (!l.first.rgba.empty()) l.slides = std::move(s);
        return l;
    });
}

void TitleScreen::close() {
    if (loading_.valid()) loading_.wait();
    if (nextLoading_.valid()) nextLoading_.wait();
    for (unsigned& t : fixed_) gl_.drop(t);
    for (unsigned* t : {&current_, &incoming_, &from_, &to_}) gl_.drop(*t);
    gl_.release();
    *this = TitleScreen{};
}

void TitleScreen::loadNext() {
    incomingReady_ = false;
    if (files_.size() < 2) return;
    file_ = (file_ + 1) % files_.size();
    nextLoading_ = std::async(std::launch::async, [d = data_, f = files_[file_]]() { return readImage(*d, f); });
}

void TitleScreen::poll() {
    if (done(loading_)) {
        Loaded l = loading_.get();
        loaded_ = true;
        menuFade_ = l.menuFade;
        if (l.slides) {
            slides_ = l.slides;
            for (const f3::Image& i : l.images) fixed_.push_back(i.rgba.empty() ? 0 : gl_.texture(0, i.width, i.height, i.rgba.data()));
            current_ = gl_.texture(0, l.first.width, l.first.height, l.first.rgba.data());
            loadNext();
        }
    }
    if (done(nextLoading_)) {
        const f3::Image i = nextLoading_.get();
        if (i.rgba.empty()) loadNext();  // esa no se puede leer: la siguiente
        else incoming_ = gl_.texture(incoming_, i.width, i.height, i.rgba.data()), incomingReady_ = true;
    }
}

void TitleScreen::show(const std::vector<uint8_t>& px, float fade, double now) {
    gl_.init(kW, kH);
    if (!to_) {  // el primero sale de negro
        const std::vector<uint8_t> none(px.size(), 0);
        to_ = gl_.texture(0, kW, kH, none.data());
    }
    std::swap(from_, to_);
    to_ = gl_.texture(to_, kW, kH, px.data());
    fade_ = fade, fadeStart_ = now;
    dirty_ = true;
}

void TitleScreen::frame(double now, const std::function<void(const std::string&)>& sound) {
    gl_.init(kW, kH);
    poll();
    const float mix = fade_ > 0 ? std::clamp(float((now - fadeStart_) / fade_), 0.0f, 1.0f) : 1.0f;
    if (fade_ > 0) dirty_ = true;
    if (mix >= 1) fade_ = 0;
    if (slides_ && wanted_) {
        auto start = [&](f3::MenuSlides::Move m) { move_ = m, moveStart_ = now, heard_ = -1; };
        if (!running_) running_ = true, start(f3::MenuSlides::kEnter);
        else if (incomingReady_ && now - moveStart_ > slides_->length(move_) + kSlideSeconds) {
            start(f3::MenuSlides::kNext);
            incomingReady_ = false;
        }
        const float len = slides_->length(move_), t = float(now - moveStart_);
        for (const auto& s : slides_->sounds(move_))
            if (s.first > heard_ && s.first <= t && sound) sound(s.second);
        if (heard_ < len) dirty_ = true;  // aún se mueve (o acaba en este fotograma)
        if (heard_ < len && t >= len && move_ == f3::MenuSlides::kNext) {
            // La que ha entrado pasa a ser la puesta; la otra textura se usa para leer la siguiente. La pose no cambia:
            // el final de «Forward» tiene la nueva en el sitio de la que entra
            slides_->at(move_, len, float(kW), float(kH), layers_);
            for (auto& l : layers_)
                if (l.texture == f3::MenuSlides::kIncoming) l.texture = f3::MenuSlides::kCurrent;
            std::swap(current_, incoming_);
            loadNext();
        } else if (heard_ < len) {
            slides_->at(move_, t, float(kW), float(kH), layers_);
        }
        heard_ = t;
    }
    if (!dirty_ || !to_) return;
    dirty_ = false;
    gl_.begin();
    for (const auto& l : layers_)
        gl_.layer(l, l.texture == f3::MenuSlides::kCurrent ? current_ : l.texture == f3::MenuSlides::kIncoming ? incoming_ : fixed_[size_t(l.texture)]);
    gl_.menu(from_, to_, mix);
    gl_.end();
}
