// android/title_gl.h en el PC: las mismas órdenes, hechas por software, para sacar capturas del menú de verdad
#include "title_gl.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace {
std::map<unsigned, f3::Image> gTex;
unsigned gNext = 1;
}

void TitleGl::init(int w, int h) {
    w_ = w, h_ = h;
}
void TitleGl::release() { *this = TitleGl{}; }

unsigned TitleGl::texture(unsigned id, int w, int h, const uint8_t* rgba) {
    if (!id) id = gNext++;
    f3::Image& i = gTex[id];
    i.width = w, i.height = h;
    i.rgba.assign(rgba, rgba + size_t(w) * size_t(h) * 4);
    return id;
}
void TitleGl::drop(unsigned& id) { gTex.erase(id), id = 0; }

void TitleGl::begin() {
    pc_.assign(size_t(w_) * size_t(h_) * 4, 0);
    for (size_t i = 3; i < pc_.size(); i += 4) pc_[i] = 255;
}
void TitleGl::layer(const f3::MenuSlides::Layer& l, unsigned tex) {
    if (!gTex.count(tex)) return;
    f3::MenuSlides::Layer one = l;
    one.texture = f3::MenuSlides::kCurrent;
    f3::paintSlides({one}, {}, &gTex[tex], nullptr, w_, h_, pc_, false);
}
void TitleGl::menu(unsigned from, unsigned to, float mix) {
    if (!gTex.count(to)) return;
    const f3::Image &a = gTex[from && gTex.count(from) ? from : to], &b = gTex[to];
    for (size_t i = 0; i < pc_.size(); i += 4) {
        float c[4];
        for (size_t k = 0; k < 4; ++k) c[k] = float(a.rgba[i + k]) * (1 - mix) + float(b.rgba[i + k]) * mix;
        for (size_t k = 0; k < 3; ++k) pc_[i + k] = uint8_t(std::lround(std::clamp(c[k] + float(pc_[i + k]) * (1 - c[3] / 255), 0.0f, 255.0f)));
    }
}
void TitleGl::end() {}
void TitleGl::draw(const float*) const {}
