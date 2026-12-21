#include "world/menu_tiles.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "data/esm.h"
#include "world/cell.h"
#include "world/esm_text.h"

namespace f3 {
namespace {

constexpr float kTrue = 2, kFalse = 1;  // como en los XML del juego
bool truth(float v) { return v > 1.5f; }

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
bool isTile(const std::string& n) {
    return n == "menu" || n == "rect" || n == "hotrect" || n == "image" || n == "text" || n == "nif" || n == "window";
}

struct Node {
    std::string name, text;
    std::map<std::string, std::string> attr;
    std::vector<Node> kids;
};

// XML tolerante: los del juego traen atributos sin espacio, raíces sueltas y entidades propias
struct Reader {
    const std::string& s;
    size_t i = 0;
    bool skipTo(const char* what) {
        size_t e = s.find(what, i);
        i = e == std::string::npos ? s.size() : e + std::strlen(what);
        return e != std::string::npos;
    }
    void read(Node& into, int depth) {
        while (i < s.size() && depth < 64) {
            size_t lt = s.find('<', i);
            into.text += s.substr(i, lt == std::string::npos ? std::string::npos : lt - i);
            if (lt == std::string::npos) { i = s.size(); return; }
            i = lt;
            if (s.compare(i, 4, "<!--") == 0) { skipTo("-->"); continue; }
            if (i + 1 < s.size() && (s[i + 1] == '?' || s[i + 1] == '!')) { skipTo(">"); continue; }
            if (i + 1 < s.size() && s[i + 1] == '/') { skipTo(">"); return; }
            Node n;
            size_t p = i + 1;
            while (p < s.size() && !std::strchr(" \t\r\n/>", s[p])) n.name += s[p++];
            n.name = lower(n.name);
            bool closed = false;
            while (p < s.size() && s[p] != '>') {
                if (s[p] == '/') { closed = true; ++p; continue; }
                if (std::strchr(" \t\r\n", s[p])) { ++p; continue; }
                std::string key, val;
                while (p < s.size() && !std::strchr("= \t\r\n/>", s[p])) key += s[p++];
                while (p < s.size() && std::strchr("= \t\r\n", s[p])) ++p;
                if (p < s.size() && s[p] == '"') {
                    size_t q = s.find('"', p + 1);
                    if (q == std::string::npos) q = s.size() - 1;
                    val = s.substr(p + 1, q - p - 1);
                    p = q + 1;
                }
                if (key.empty()) ++p;
                n.attr[lower(key)] = val;
                closed = false;
            }
            i = std::min(p + 1, s.size());
            if (!closed) read(n, depth + 1);
            into.kids.push_back(std::move(n));
        }
    }
};

MenuOp toOp(const Node& n) {
    MenuOp o;
    o.op = n.name;
    auto a = n.attr.find("src");
    if (a != n.attr.end()) o.src = a->second;
    a = n.attr.find("trait");
    if (a != n.attr.end()) o.trait = lower(a->second);
    o.text = trim(n.text);
    for (const Node& k : n.kids) o.sub.push_back(toOp(k));
    return o;
}

std::unique_ptr<MenuTile> clone(const MenuTile& t, MenuTile* parent) {
    auto c = std::make_unique<MenuTile>();
    c->type = t.type, c->name = t.name, c->traits = t.traits, c->parent = parent;
    for (const auto& k : t.kids) c->kids.push_back(clone(*k, c.get()));
    return c;
}

void blend(uint8_t* d, const float rgb[3], float a) {
    a = std::clamp(a, 0.0f, 1.0f);
    for (int k = 0; k < 3; ++k) d[k] = uint8_t(std::clamp(rgb[k] * a + d[k] * (1 - a), 0.0f, 255.0f));
    d[3] = 255;
}

void sample(const uint8_t* px, int w, int h, float x, float y, float out[4]) {
    x = std::clamp(x - 0.5f, 0.0f, float(w - 1)), y = std::clamp(y - 0.5f, 0.0f, float(h - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float fx = x - x0, fy = y - y0;
    for (int k = 0; k < 4; ++k) {
        auto at = [&](int xx, int yy) { return float(px[(size_t(yy) * w + xx) * 4 + k]); };
        out[k] = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
    }
}

// Color de interfaz del menú principal (ajuste del juego, no está en los XML)
constexpr float kMainMenuColor[3] = {199, 255, 165};

}  // namespace

MenuTile* MenuTile::find(const std::string& wanted) {
    if (name == wanted) return this;
    for (auto& k : kids)
        if (MenuTile* f = k->find(wanted)) return f;
    return nullptr;
}

std::string utf8ToCp1252(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const uint8_t c = uint8_t(s[i]);
        if (c < 0x80) o += char(c);
        else if ((c == 0xC2 || c == 0xC3) && i + 1 < s.size()) o += char(((c & 3) << 6) | (uint8_t(s[++i]) & 0x3F));
        else {
            while (i + 1 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80) ++i;
            o += '?';
        }
    }
    return o;
}

bool MenuDoc::parse(const std::string& xml, MenuTile* into, int depth) {
    if (depth > 8) return false;
    Node top;
    Reader{xml}.read(top, 0);
    struct Build {
        MenuDoc& d;
        int depth;
        void run(const Node& n, MenuTile* t) {
            for (const Node& k : n.kids) {
                if (k.name == "include") {
                    auto a = k.attr.find("src");
                    std::vector<uint8_t> b;
                    if (a != k.attr.end() && d.data_.read("menus\\prefabs\\" + a->second, b))
                        d.parse(std::string(b.begin(), b.end()), t, depth + 1);
                } else if (k.name == "template") {
                    auto h = std::make_unique<MenuTile>();
                    run(k, h.get());
                    auto a = k.attr.find("name");
                    if (a != k.attr.end()) d.templates_[a->second] = std::move(h);
                } else if (isTile(k.name)) {
                    auto c = std::make_unique<MenuTile>();
                    c->type = k.name, c->parent = t;
                    auto a = k.attr.find("name");
                    if (a != k.attr.end()) c->name = a->second;
                    run(k, c.get());
                    t->kids.push_back(std::move(c));
                } else {
                    t->traits[k.name] = toOp(k);
                }
            }
        }
    };
    Build{*this, depth}.run(top, into);
    return true;
}

bool MenuDoc::load(const std::string& path, std::string* error) {
    std::vector<uint8_t> b;
    globals_ = std::make_unique<MenuTile>();
    if (data_.read("menus\\globals.xml", b)) parse(std::string(b.begin(), b.end()), globals_.get(), 0);
    if (!data_.read("menus\\" + path, b)) {
        if (error) *error = "no está menus\\" + path;
        return false;
    }
    root_ = std::make_unique<MenuTile>();
    return parse(std::string(b.begin(), b.end()), root_.get(), 0);
}

MenuTile* MenuDoc::instance(const std::string& templ, MenuTile* parent) {
    auto it = templates_.find(templ);
    if (it == templates_.end() || it->second->kids.empty() || !parent) return nullptr;
    parent->kids.push_back(clone(*it->second->kids[0], parent));
    return parent->kids.back().get();
}

void MenuDoc::removeKids(MenuTile* p, const std::string& name) {
    p->kids.erase(std::remove_if(p->kids.begin(), p->kids.end(), [&](const auto& k) { return k->name == name; }), p->kids.end());
}

void MenuDoc::set(MenuTile* t, const std::string& trait, float v) { set(t, trait, std::to_string(v)); }
void MenuDoc::set(MenuTile* t, const std::string& trait, const std::string& v) {
    if (!t) return;
    MenuOp o;
    o.text = v;
    t->traits[trait] = o;
}

MenuDoc::Value MenuDoc::literal(const std::string& s) const {
    static const std::map<std::string, float> kNames = {
        {"&true;", kTrue}, {"&false;", kFalse}, {"&xbox;", kFalse}, {"&xenon;", kFalse}, {"&console;", kFalse},
        {"&left;", 1.0f}, {"&center;", 2.0f}, {"&right;", 4.0f}, {"&scale;", -1.0f},
        {"&nosystemcolor;", 0.0f}, {"&hudmain;", 1.0f}, {"&mainmenu;", 3.0f}};
    Value v;
    auto it = kNames.find(lower(s));
    if (it != kNames.end()) { v.n = it->second; return v; }
    char* end = nullptr;
    v.n = std::strtof(s.c_str(), &end);
    if (s.empty() || (end && *end == 0)) return v;
    v.str = true, v.n = 0, v.s = s;
    return v;
}

MenuTile* MenuDoc::source(MenuTile* t, const std::string& src) {
    const size_t p = src.find('(');
    const std::string fn = lower(src.substr(0, p));
    const std::string arg = p == std::string::npos ? "" : src.substr(p + 1, src.find(')', p) - p - 1);
    MenuTile* up = t->parent;
    if (p != std::string::npos) {
        if (fn == "me") return t;
        if (fn == "parent") return up;
        if (fn == "grandparent") return up ? up->parent : nullptr;
        if (fn == "io") return root_ && !root_->kids.empty() ? root_->kids[0].get() : nullptr;
        if (fn == "globals" || fn == "strings") return globals_ && !globals_->kids.empty() ? globals_->kids[0].get() : nullptr;
        MenuTile* in = fn == "sibling" ? up : fn == "child" ? t : nullptr;
        if (in)
            for (auto& k : in->kids)
                if (k->name == arg) return k.get();
        return nullptr;
    }
    return root_ ? root_->find(src) : nullptr;
}

MenuDoc::Value MenuDoc::operand(MenuTile* t, const MenuOp& o) {
    if (!o.src.empty()) {
        if (lower(o.src) == "screen()") {
            Value v;
            v.n = o.trait == "width" ? float(kW) : o.trait == "height" ? float(kH)
                : o.trait == "cropx" || o.trait == "cropy" ? 15.0f : o.trait == "resolutionconverter" ? 1.0f : 0.0f;
            return v;
        }
        MenuTile* s = source(t, o.src);
        return s ? trait(s, o.trait) : Value{};
    }
    if (o.sub.empty()) return literal(o.text);
    Value v;
    for (const MenuOp& k : o.sub) {
        const Value x = operand(t, k);
        const std::string& p = k.op;
        auto yes = [](bool b) { return b ? kTrue : kFalse; };
        if (p == "copy") { v = x; continue; }
        if (p == "add") v.n += x.n;
        else if (p == "sub") v.n -= x.n;
        else if (p == "mul" || p == "mult") v.n *= x.n;
        else if (p == "div") v.n = x.n != 0 ? v.n / x.n : 0;
        else if (p == "min") v.n = std::min(v.n, x.n);
        else if (p == "max") v.n = std::max(v.n, x.n);
        else if (p == "gt") v.n = yes(v.n > x.n);
        else if (p == "gte") v.n = yes(v.n >= x.n);
        else if (p == "lt") v.n = yes(v.n < x.n);
        else if (p == "lte") v.n = yes(v.n <= x.n);
        else if (p == "eq") v.n = yes(v.n == x.n);
        else if (p == "neq") v.n = yes(v.n != x.n);
        else if (p == "and") v.n = yes(truth(v.n) && truth(x.n));
        else if (p == "or") v.n = yes(truth(v.n) || truth(x.n));
        else if (p == "not") v.n = yes(!truth(x.n));
        else if (p == "onlyif") { if (!truth(x.n)) v = Value{}; }
        else if (p == "onlyifnot") { if (truth(x.n)) v = Value{}; }
    }
    return v;
}

MenuDoc::Value MenuDoc::trait(MenuTile* t, const std::string& name) {
    Value v;
    if (name == "filewidth" || name == "fileheight") {
        if (const Image* i = texture(string(t, "filename"))) v.n = float(name == "filewidth" ? i->width : i->height);
        return v;
    }
    auto it = t->traits.find(name);
    if (it == t->traits.end()) {
        if (t->type == "text" && (name == "width" || name == "height")) {
            const int f = int(number(t, "font"));
            v.n = name == "width" ? textWidth(f, string(t, "string")) : lineHeight(f);
        } else if (name == "visible") v.n = kTrue;
        else if (name == "alpha" || name == "brightness") v.n = 255;
        else if (name == "zoom") v.n = 100;
        else if (name == "systemcolor" && t->parent) return trait(t->parent, name);  // sin color propio, el del padre
        return v;
    }
    int& busy = t->busy[name];
    if (busy) return v;
    busy = 1;
    v = operand(t, it->second);
    busy = 0;
    return v;
}

float MenuDoc::number(MenuTile* t, const std::string& n) { return t ? trait(t, n).n : 0; }
std::string MenuDoc::string(MenuTile* t, const std::string& n) { return t ? trait(t, n).s : std::string(); }

const Image* MenuDoc::texture(const std::string& file) {
    if (file.empty()) return nullptr;
    auto it = images_.find(file);
    if (it == images_.end()) {
        std::vector<uint8_t> b;
        Image img;
        const std::string path = lower(file).rfind("textures\\", 0) == 0 ? file : "textures\\" + file;
        if (!data_.read(path, b) || !decodeDds(b.data(), b.size(), img, 1024)) img = Image{};
        it = images_.emplace(file, std::move(img)).first;
    }
    return it->second.rgba.empty() ? nullptr : &it->second;
}

const MenuDoc::Font* MenuDoc::font(int id) {
    // Nombres de fábrica de las ocho fuentes (sección Fonts del .ini del juego)
    static const char* const kFiles[9] = {"", "glow_monofonto_large", "monofonto_large", "glow_monofonto_medium",
        "monofonto_verylarge02_dialogs2", "fixedsys_comp_uniform_width", "glow_monofonto_vl_dialogs",
        "baked-in_monofonto_large", "glow_futura_caps_large"};
    if (id < 1 || id > 8) return nullptr;
    auto it = fonts_.find(id);
    if (it != fonts_.end()) return it->second.get();
    auto& slot = fonts_[id];
    std::vector<uint8_t> fnt, tex;
    const std::string base = std::string("textures\\fonts\\") + kFiles[id];
    // .fnt: cabecera de 296 bytes y 256 letras de 14 floats; .tex: ancho, alto y RGBA
    if (!data_.read(base + ".fnt", fnt) || fnt.size() < 296 + 256 * 56 || !data_.read(base + "_0_lod_a.tex", tex) || tex.size() < 8)
        return nullptr;
    auto f = std::make_unique<Font>();
    uint32_t w, h;
    std::memcpy(&w, tex.data(), 4), std::memcpy(&h, tex.data() + 4, 4);
    if (!w || !h || w > 4096 || h > 4096 || tex.size() < 8 + size_t(w) * h * 4) return nullptr;
    f->w = int(w), f->h = int(h);
    f->px.assign(tex.begin() + 8, tex.begin() + 8 + ptrdiff_t(size_t(w) * h * 4));
    std::memcpy(&f->height, fnt.data(), 4);
    for (int c = 0; c < 256; ++c) {
        float v[14];
        std::memcpy(v, fnt.data() + 296 + c * 56, sizeof v);
        f->g[c] = {v[1], v[2], v[7], v[8], v[9], v[10], v[11], v[12], v[13]};
        f->ascent = std::max(f->ascent, v[13]);
    }
    slot = std::move(f);
    return slot.get();
}

float MenuDoc::textWidth(int id, const std::string& s) {
    const Font* f = font(id);
    float w = 0;
    if (f)
        for (char c : s) w += f->g[uint8_t(c)].left + f->g[uint8_t(c)].w + f->g[uint8_t(c)].right;
    return w;
}
float MenuDoc::lineHeight(int id) { const Font* f = font(id); return f ? f->height : 0; }

void MenuDoc::text(std::vector<uint8_t>& out, const Font& f, float x, float y, const std::string& s, const float rgb[3], float a) {
    for (char ch : s) {
        const Glyph& g = f.g[uint8_t(ch)];
        x += g.left;
        const float top = y + f.ascent - g.ascent;
        for (int py = std::max(0, int(top)); py < std::min(float(kH), top + g.h); ++py)
            for (int px = std::max(0, int(x)); px < std::min(float(kW), x + g.w); ++px) {
                const float tx = (px + 0.5f - x) / g.w, ty = (py + 0.5f - top) / g.h;
                if (tx < 0 || ty < 0 || tx > 1 || ty > 1) continue;
                float c[4];
                sample(f.px.data(), f.w, f.h, (g.u0 + (g.u1 - g.u0) * tx) * f.w, (g.v0 + (g.v1 - g.v0) * ty) * f.h, c);
                const float col[3] = {c[0] * rgb[0] / 255, c[1] * rgb[1] / 255, c[2] * rgb[2] / 255};
                blend(&out[(size_t(py) * kW + px) * 4], col, c[3] / 255 * a);
            }
        x += g.w + g.right;
    }
}

void MenuDoc::drawText(std::vector<uint8_t>& out, int id, float x, float y, const std::string& s) {
    if (const Font* f = font(id)) text(out, *f, x, y, s, kMainMenuColor, 1);
}

bool MenuDoc::drawTexture(std::vector<uint8_t>& out, const std::string& path) {
    const Image* i = texture(path);
    if (!i) return false;
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            float c[4];
            sample(i->rgba.data(), i->width, i->height, (x + 0.5f) * i->width / kW, (y + 0.5f) * i->height / kH, c);
            blend(&out[(size_t(y) * kW + x) * 4], c, c[3] / 255);
        }
    // Son grandes (4 MB) y hay decenas: solo se guarda la última
    if (lastFull_ != path) images_.erase(lastFull_), lastFull_ = path;
    return true;
}

void MenuDoc::draw(std::vector<uint8_t>& out) {
    struct Item { MenuTile* t; float x, y, depth; };
    std::vector<Item> list;
    struct Walk {
        MenuDoc& d;
        std::vector<Item>& list;
        void run(MenuTile* t, float ox, float oy, float depth) {
            if (!truth(d.number(t, "visible"))) return;
            const float x = ox + d.number(t, "x"), y = oy + d.number(t, "y");
            depth += d.number(t, "depth");
            if (t->type == "image" || t->type == "text") list.push_back({t, x, y, depth});
            const bool locus = truth(d.number(t, "locus"));  // sin locus, los hijos cuelgan del origen de arriba
            for (auto& k : t->kids) run(k.get(), locus ? x : ox, locus ? y : oy, depth);
        }
    };
    if (root_)
        for (auto& k : root_->kids) Walk{*this, list}.run(k.get(), 0, 0, 0);
    std::stable_sort(list.begin(), list.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
    for (const Item& it : list) {
        const float alpha = number(it.t, "alpha") / 255;
        if (alpha <= 0) continue;
        const float light = number(it.t, "brightness") / 255;
        float rgb[3] = {255, 255, 255};
        if (number(it.t, "systemcolor") != 0) std::memcpy(rgb, kMainMenuColor, sizeof rgb);
        if (it.t->type == "text") {
            const Font* f = font(int(number(it.t, "font")));
            if (!f) continue;
            const std::string s = string(it.t, "string");
            const float j = number(it.t, "justify"), w = textWidth(int(number(it.t, "font")), s);
            text(out, *f, it.x - (j == 2 ? w / 2 : j == 4 ? w : 0), it.y, s, rgb, alpha);
            continue;
        }
        const std::string file = string(it.t, "filename");
        const Image* img = texture(file);
        const bool solid = !img && lower(file).find("solid.dds") != std::string::npos;  // en un atlas: blanco liso
        if (!img && !solid) continue;
        const float w = number(it.t, "width"), h = number(it.t, "height"), zoom = number(it.t, "zoom") / 100;
        for (int y = std::max(0, int(std::lround(it.y))); y < std::min(kH, int(std::lround(it.y + h))); ++y)
            for (int x = std::max(0, int(std::lround(it.x))); x < std::min(kW, int(std::lround(it.x + w))); ++x) {
                float c[4] = {255, 255, 255, 255};
                if (img) {
                    float u = (x + 0.5f - it.x), v = (y + 0.5f - it.y);
                    if (zoom > 0) u /= zoom, v /= zoom;
                    else u *= img->width / w, v *= img->height / h;
                    if (u > img->width || v > img->height) continue;
                    sample(img->rgba.data(), img->width, img->height, u, v, c);
                }
                const float col[3] = {c[0] * rgb[0] / 255 * light, c[1] * rgb[1] / 255 * light, c[2] * rgb[2] / 255 * light};
                blend(&out[(size_t(y) * kW + x) * 4], col, c[3] / 255 * alpha);
            }
    }
}

void StartMenuView::render(const State& s, std::vector<uint8_t>& out) {
    out.assign(size_t(MenuDoc::kW) * MenuDoc::kH * 4, 0);
    for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    if (s.page == Page::kLogo) {
        static const char* const kFiles[kLogos] = {"interface\\loading\\loading_screen_bethsoft.dds",
            "interface\\loading\\loading_screen_bgs.dds", "interface\\loading\\loading_screen_legal.dds"};
        doc_.drawTexture(out, kFiles[std::clamp(s.logo, 0, kLogos - 1)]);
        return;
    }
    if (!slides_.empty()) doc_.drawTexture(out, slides_[size_t(s.slide) % slides_.size()]);
    if (s.page == Page::kCredits) {
        for (int i = 0; i < kCreditRows && s.first + i < int(s.items.size()); ++i) {
            const std::string line = utf8ToCp1252(s.items[size_t(s.first + i)]);
            doc_.drawText(out, 7, (MenuDoc::kW - doc_.textWidth(7, line)) / 2, 60 + i * 42.0f, line);
        }
        return;
    }
    // Lo que en el juego pone el código y no el XML: opacidades, filas de la lista y cuál está elegida
    const bool load = s.page == Page::kLoad;
    MenuDoc::set(doc_.find("main_title"), "alpha", load ? 0.0f : 255.0f);
    for (const char* name : {"main_container", "saveload_container"}) {
        MenuTile* box = doc_.find(name);
        if (!box) continue;
        const bool on = load == (std::strcmp(name, "saveload_container") == 0);
        doc_.removeKids(box, "lb_item_hotrect");
        MenuDoc::set(box, "_alpha", on ? 255.0f : 0.0f);
        MenuDoc::set(box, "_enabled", on ? kTrue : kFalse);
        if (!on) continue;
        const float row = doc_.number(doc_.find("StartMenu"), "_item_height");
        const int shown = std::min(kRows, int(s.items.size()) - s.first);
        MenuDoc::set(box, "_number_of_visible_items", float(shown));
        MenuDoc::set(box, "height", float(shown) * row);
        MenuDoc::set(box, "_highlight_y", float(s.selected - s.first) * row);
        MenuDoc::set(box, "_selected_height", row);
        MenuDoc::set(box->find("lb_scrollbar"), "_number_of_items", float(shown));
        MenuDoc::set(box->find("lb_scrollbar"), "_current_value", 0.0f);
        MenuDoc::set(box->find("lb_scrollbar"), "visible", int(s.items.size()) > shown ? kTrue : kFalse);
        for (int i = 0; i < shown; ++i) {
            MenuTile* t = doc_.instance("lb_item_template", box);
            if (!t) break;
            MenuDoc::set(t, "string", utf8ToCp1252(s.items[size_t(s.first + i)]));
            MenuDoc::set(t, "_y", float(i) * row);
            MenuDoc::set(t, "listindex", float(i));
            MenuDoc::set(t, "_selected", s.first + i == s.selected ? kTrue : kFalse);
        }
    }
    doc_.draw(out);
}

std::vector<std::string> menuSlides(const EsmFile& esm, const GameData& data) {
    std::vector<std::string> out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("LSCR") || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("ICON")) {
                const std::string p = lower(zstring(s));
                if (std::find(out.begin(), out.end(), p) == out.end() && data.exists("textures\\" + p)) out.push_back(p);
            }
    }
    return out;
}

}  // namespace f3
