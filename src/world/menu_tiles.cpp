#include "world/whats_new.h"
#include "world/menu_tiles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "data/esm.h"
#include "world/cell.h"
#include "world/esm_text.h"

namespace f3 {
namespace {

constexpr float kTrue = 1, kFalse = 0;  // como en los XML del juego (_scrollbar_vis: -1 si no se dice, 1 siempre)
bool truth(float v) { return v != 0; }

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

// transparent: color sin multiplicar (V.A.T.S.); overlay: multiplicado por su alfa (el menú de inicio sobre sus láminas)
void blend(uint8_t* d, const float rgb[3], float a, bool transparent, bool overlay) {
    a = std::clamp(a, 0.0f, 1.0f);
    if (transparent && d[3] < 255) {
        const float under = d[3] / 255.0f * (1 - a), all = a + under;
        if (all <= 0) return;
        for (int k = 0; k < 3; ++k) d[k] = uint8_t(std::clamp((rgb[k] * a + d[k] * under) / all, 0.0f, 255.0f));
        d[3] = uint8_t(std::lround(all * 255));
        return;
    }
    for (int k = 0; k < 3; ++k) d[k] = uint8_t(std::clamp(rgb[k] * a + d[k] * (1 - a), 0.0f, 255.0f));
    d[3] = overlay ? uint8_t(std::lround(255 * a + d[3] * (1 - a))) : 255;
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

}  // namespace

MenuTile* MenuTile::find(const std::string& wanted) {
    if (name == wanted) return this;
    for (auto& k : kids)
        if (MenuTile* f = k->find(wanted)) return f;
    return nullptr;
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
    changed();
    return parent->kids.back().get();
}

void MenuDoc::removeKids(MenuTile* p, const std::string& name) {
    changed();
    p->kids.erase(std::remove_if(p->kids.begin(), p->kids.end(), [&](const auto& k) { return k->name == name; }), p->kids.end());
}

void MenuDoc::set(MenuTile* t, const std::string& trait, float v) { set(t, trait, std::to_string(v)); }
void MenuDoc::set(MenuTile* t, const std::string& trait, const std::string& v) {
    if (!t) return;
    MenuOp o;
    o.text = v;
    t->traits[trait] = o;
    t->knownRound = 0;
}

MenuDoc::Value MenuDoc::literal(const std::string& s) const {
    static const std::map<std::string, float> kNames = {
        {"&true;", kTrue}, {"&false;", kFalse}, {"&xbox;", kFalse}, {"&xenon;", kFalse}, {"&console;", kFalse},
        {"&left;", 1.0f}, {"&center;", 2.0f}, {"&right;", 4.0f}, {"&up;", 8.0f}, {"&down;", 16.0f}, {"&scale;", -1.0f},
        {"&nosystemcolor;", 0.0f}, {"&hudmain;", 1.0f}, {"&pipboy;", 2.0f}, {"&mainmenu;", 3.0f},
        {"&default_accept;", 21.0f}, {"&xbuttona;", 21.0f}, {"&xbuttonb;", 22.0f}, {"&xbuttonx;", 23.0f},
        {"&xbuttony;", 24.0f}, {"&xbuttonlt;", 25.0f}, {"&xbuttonrt;", 26.0f}, {"&xbuttonlb;", 27.0f},
        {"&xbuttonrb;", 28.0f}, {"&xbuttonls;", 29.0f}, {"&xbuttonrs;", 30.0f}};
    Value v;
    if (console_ && lower(s) == "&xbox;") { v.n = kTrue; return v; }
    if (s.size() > 3 && s.compare(0, 2, "&-") == 0) {  // rótulo del programa (a alguno le falta el ; final)
        v.str = true;
        if (label) v.s = utf8ToGameText(label(s.substr(2, s.size() - (s.back() == ';' ? 3 : 2))));
        return v;
    }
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
        if (in && arg.empty()) {  // sin nombre: el primer hijo, o el hermano de antes
            if (fn == "child") return t->kids.empty() ? nullptr : t->kids[0].get();
            MenuTile* before = nullptr;
            for (auto& k : up->kids) {
                if (k.get() == t) return before;
                before = k.get();
            }
            return nullptr;
        }
        if (in)
            for (auto& k : in->kids)
                if (k->name == arg) return k.get();
        return nullptr;
    }
    if (!memo_) return root_ ? root_->find(src) : nullptr;
    auto it = byName_.find(src);
    if (it == byName_.end()) it = byName_.emplace(src, root_ ? root_->find(src) : nullptr).first;
    return it->second;
}

MenuDoc::Value MenuDoc::operand(MenuTile* t, const MenuOp& o) {
    if (!o.src.empty()) {
        if (lower(o.src) == "screen()") {
            Value v;
            v.n = o.trait == "width" ? float(w_) : o.trait == "height" ? float(h_)
                : o.trait == "cropx" || o.trait == "cropy" ? 15.0f : o.trait == "resolutionconverter" ? 1.0f : 0.0f;
            return v;
        }
        MenuTile* s = source(t, o.src);
        return s ? trait(s, o.trait) : Value{};
    }
    if (o.sub.empty()) return literal(o.text);
    Value v;
    for (const MenuOp& k : o.sub) {
        // copy de un rasgo que acaba en "_": se le pone detrás el número que hay (_filename_ -> _filename_1)
        if (k.op == "copy" && !k.src.empty() && !k.trait.empty() && k.trait.back() == '_') {
            MenuTile* from = source(t, k.src);
            v = from ? trait(from, k.trait + std::to_string(int(v.n))) : Value{};
            continue;
        }
        const Value x = operand(t, k);
        const std::string& p = k.op;
        auto yes = [](bool b) { return b ? kTrue : kFalse; };
        if (p == "copy" || p == "ref") { v = x; continue; }
        if (p == "add") v.n += x.n;
        else if (p == "sub") v.n -= x.n;
        else if (p == "mul" || p == "mult") v.n *= x.n;
        else if (p == "div") v.n = x.n != 0 ? v.n / x.n : 0;
        else if (p == "mod") v.n = x.n != 0 ? std::fmod(v.n, x.n) : 0;
        else if (p == "floor") v.n = std::floor(v.n);
        else if (p == "ceil") v.n = std::ceil(v.n);
        else if (p == "abs") v.n = std::fabs(v.n);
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
    if (memo_) {
        if (t->knownRound != round_) t->known.clear(), t->knownRound = round_;
        else if (auto k = t->known.find(name); k != t->known.end()) {
            v.n = k->second.n, v.s = k->second.s, v.str = k->second.str;
            return v;
        }
    }
    auto it = t->traits.find(name);
    const bool given = it != t->traits.end();
    if (!given && (name == "filewidth" || name == "fileheight")) {
        if (const Image* i = texture(string(t, "filename"))) v.n = float(name == "filewidth" ? i->width : i->height);
        if (const float z = t->traits.count("zoom") ? number(t, "zoom") : 0; z > 0) v.n *= z / 100;  // ya ampliada
        return v;
    }
    if (!given) {
        if (t->type == "text" && (name == "width" || name == "height")) {
            const int f = int(number(t, "font")) ? int(number(t, "font")) : 2;
            const std::vector<std::string> all = lines(f, string(t, "string"), number(t, "wrapwidth"));
            if (name == "height") v.n = lineHeight(f) * float(std::max<size_t>(1, all.size()));
            else
                for (const std::string& l : all) v.n = std::max(v.n, textWidth(f, l));
        } else if (name == "childcount") v.n = float(t->kids.size());
        else if (name == "visible") v.n = kTrue;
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
    if (memo_) t->known[name] = {v.n, v.s, v.str};
    return v;
}

float MenuDoc::number(MenuTile* t, const std::string& n) { return t ? trait(t, n).n : 0; }
std::string MenuDoc::string(MenuTile* t, const std::string& n) {
    if (!t) return {};
    const Value v = trait(t, n);
    if (v.str || !v.s.empty() || t->type != "text" || !t->traits.count(n)) return v.s;
    if (v.n == 0 && t->traits[n].sub.empty() && t->traits[n].src.empty() && t->traits[n].text.empty()) return {};
    char b[32];  // un número enseñado como texto
    std::snprintf(b, sizeof b, "%.0f", v.n);
    return b;
}

void MenuDoc::putTexture(const std::string& name, int w, int h, std::vector<uint8_t> rgba) {
    Image& i = images_[name];
    i.width = w, i.height = h, i.rgba = std::move(rgba);
    changed();
}

// Atlas de los menús: muchos dibujos pequeños están juntos en una textura; el .tai dice dónde
void MenuDoc::readAtlas() {
    atlasRead_ = true;
    std::vector<uint8_t> b;
    if (!data_.read("textures\\interface\\interfaceshared.tai", b)) return;
    const std::string all(b.begin(), b.end());
    for (size_t a = 0; a < all.size();) {
        size_t e = all.find('\n', a);
        if (e == std::string::npos) e = all.size();
        char name[128], file[128];
        int n;
        float u = 0, v = 0, w0 = 0, w = 0, h = 0;
        if (all[a] != '#' && std::sscanf(all.substr(a, e - a).c_str(), "%127s %127[^,], %d, 2D, %f, %f, %f, %f, %f", name, file, &n, &u, &v, &w0, &w, &h) == 8)
            atlas_[lower(name)] = {lower(file), u, v, w, h};
        a = e + 1;
    }
}

std::vector<std::string> MenuDoc::lines(int id, const std::string& s, float width) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= s.size();) {
        size_t e = s.find('\n', a);
        if (e == std::string::npos) e = s.size();
        std::string part = s.substr(a, e - a);
        if (!part.empty() && part.back() == '\r') part.pop_back();
        a = e + 1;
        if (width <= 0) { out.push_back(part); continue; }
        std::string line;
        for (size_t i = 0; i < part.size();) {
            size_t sp = part.find(' ', i);
            if (sp == std::string::npos) sp = part.size();
            const std::string word = part.substr(i, sp - i);
            if (!line.empty() && textWidth(id, line + " " + word) > width) out.push_back(line), line = word;
            else line += (line.empty() ? "" : " ") + word;
            i = sp + 1;
        }
        out.push_back(line);
    }
    return out;
}

const Image* MenuDoc::texture(const std::string& file) {
    if (file.empty()) return nullptr;
    auto it = images_.find(file);
    if (it == images_.end()) {
        std::vector<uint8_t> b;
        Image img;
        const std::string path = lower(file).rfind("textures\\", 0) == 0 ? file : "textures\\" + file;
        if (!atlasRead_) readAtlas();
        const std::string base = lower(file.substr(file.find_last_of('\\') + 1));
        if (auto p = data_.exists(path) ? atlas_.end() : atlas_.find(base); p != atlas_.end()) {
            const Piece at = p->second;
            const Image* whole = texture("interface\\" + at.file);
            if (whole) {
                const int x0 = int(at.u * float(whole->width)), y0 = int(at.v * float(whole->height));
                img.width = std::max(1, int(std::lround(at.w * float(whole->width)))), img.height = std::max(1, int(std::lround(at.h * float(whole->height))));
                img.rgba.resize(size_t(img.width) * size_t(img.height) * 4);
                for (int y = 0; y < img.height; ++y)
                    for (int x = 0; x < img.width; ++x)
                        std::memcpy(&img.rgba[(size_t(y) * size_t(img.width) + size_t(x)) * 4],
                                    &whole->rgba[(size_t(std::min(y0 + y, whole->height - 1)) * size_t(whole->width) + size_t(std::min(x0 + x, whole->width - 1))) * 4], 4);
            }
        } else if (!data_.read(path, b) || !decodeDds(b.data(), b.size(), img, 1024)) img = Image{};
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
    }
    // Los menús dan la altura contando con que la línea base queda bajo "y" lo que mide una minúscula: así salen centrados
    // los textos en sus recuadros (text_box.xml, listas)
    f->ascent = f->g['x'].ascent;
    if (textCharset() == Charset::kCyrillic && !hasCyrillic(*f)) addCyrillic(*f);
    else if (f->g[size_t('a')].w <= 0) {  // la de los títulos grandes, sin minúsculas: é, à, ç... con su mayúscula
        for (size_t c = 0xE0; c < 0xFF; ++c)
            if (f->g[c].w <= 0 && c != 0xF7) f->g[c] = f->g[c - 0x20];
    }
    for (size_t c : {0xAB, 0xBB})  // « »
        if (f->g[c].w <= 0) f->g[c] = f->g[size_t('"')];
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
bool MenuDoc::hasLetters(int id, const std::string& s) {
    const Font* f = font(id);
    return f && (textCharset() != Charset::kCyrillic || hasCyrillic(*f)) && std::all_of(s.begin(), s.end(), [&](char c) {
        const Glyph& g = f->g[uint8_t(c)];
        return c == ' ' || (g.w > 0 && g.h > 0);
    });
}
float MenuDoc::lineHeight(int id) { const Font* f = font(id); return f ? f->height : 0; }

void MenuDoc::text(std::vector<uint8_t>& out, const Font& f, float x, float y, const std::string& s, const float rgb[3], float a,
                   const Clip& clip) {
    x = std::round(x), y = std::round(y);  // letras nítidas
    for (char ch : s) {
        const Glyph& g = f.g[uint8_t(ch)];
        x += g.left;
        if (g.w <= 0 || g.h <= 0) { x += g.w + g.right; continue; }
        const float top = y + f.ascent - g.ascent;
        for (int py = int(std::max(clip.y0, std::floor(top))); py < std::min(clip.y1, top + g.h); ++py)
            for (int px = int(std::max(clip.x0, std::floor(x))); px < std::min(clip.x1, x + g.w); ++px) {
                const float tx = (px + 0.5f - x) / g.w, ty = (py + 0.5f - top) / g.h;
                if (tx < 0 || ty < 0 || tx > 1 || ty > 1) continue;
                float c[4];
                sample(f.px.data(), f.w, f.h, (g.u0 + (g.u1 - g.u0) * tx) * f.w, (g.v0 + (g.v1 - g.v0) * ty) * f.h, c);
                const float col[3] = {c[0] * rgb[0] / 255, c[1] * rgb[1] / 255, c[2] * rgb[2] / 255};
                blend(&out[(size_t(py) * size_t(w_) + size_t(px)) * 4], col, c[3] / 255 * a, transparent_, overlay_);
            }
        x += g.w + g.right;
    }
}

void MenuDoc::drawText(std::vector<uint8_t>& out, int id, float x, float y, const std::string& s) {
    if (const Font* f = font(id)) text(out, *f, x, y, s, color_, 1, {0, 0, float(w_), float(h_)});
}

bool MenuDoc::drawTexture(std::vector<uint8_t>& out, const std::string& path) {
    const Image* i = texture(path);
    if (!i) return false;
    for (int y = 0; y < h_; ++y)
        for (int x = 0; x < w_; ++x) {
            float c[4];
            sample(i->rgba.data(), i->width, i->height, (x + 0.5f) * i->width / w_, (y + 0.5f) * i->height / h_, c);
            blend(&out[(size_t(y) * size_t(w_) + size_t(x)) * 4], c, c[3] / 255, transparent_, overlay_);
        }
    // Son grandes (4 MB) y hay decenas: solo se guarda la última
    if (lastFull_ != path) images_.erase(lastFull_), lastFull_ = path;
    return true;
}

void MenuDoc::draw(std::vector<uint8_t>& out) {
    struct Item { MenuTile* t; float x, y, depth; Clip clip; };
    std::vector<Item> list;
    changed();
    memo_ = true;
    byName_.clear();
    placed_.clear();
    struct Walk {
        MenuDoc& d;
        std::vector<Item>& list;
        void run(MenuTile* t, float ox, float oy, float depth, Clip clip) {
            if (!truth(d.number(t, "visible"))) return;
            const float x = ox + d.number(t, "x"), y = oy + d.number(t, "y");
            d.placed_[t] = {x, y, clip};
            depth += d.number(t, "depth");
            // Rectángulos: con dibujo propio, o lisos si traen brillo (el fondo de lo elegido)
            const bool box = t->type == "rect" || t->type == "hotrect";
            if (t->type == "image" || t->type == "text" || (box && (t->traits.count("filename") || t->traits.count("brightness"))))
                list.push_back({t, x, y, depth, clip});
            if (truth(d.number(t, "clipwindow"))) {
                clip.x0 = std::max(clip.x0, x), clip.x1 = std::min(clip.x1, x + d.number(t, "width"));
                clip.y0 = std::max(clip.y0, y), clip.y1 = std::min(clip.y1, y + d.number(t, "height"));
            }
            const bool locus = truth(d.number(t, "locus"));  // sin locus, los hijos cuelgan del origen de arriba
            for (auto& k : t->kids) run(k.get(), locus ? x : ox, locus ? y : oy, depth, clip);
        }
    };
    if (root_)
        for (auto& k : root_->kids) Walk{*this, list}.run(k.get(), 0, 0, 0, {0, 0, float(w_), float(h_)});
    std::stable_sort(list.begin(), list.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
    for (const Item& it : list) {
        const float alpha = number(it.t, "alpha") / 255;
        if (alpha <= 0) continue;
        const float light = number(it.t, "brightness") / 255;
        float rgb[3] = {255, 255, 255};
        if (number(it.t, "systemcolor") != 0) std::memcpy(rgb, color_, sizeof rgb);
        if (it.t->type == "text") {
            const int id = int(number(it.t, "font")) ? int(number(it.t, "font")) : 2;
            const Font* f = font(id);
            if (!f) continue;
            const float j = number(it.t, "justify");
            float y = it.y;
            for (float& c : rgb) c *= light;
            for (const std::string& s : lines(id, string(it.t, "string"), number(it.t, "wrapwidth"))) {
                const float w = j == 2 || j == 4 ? textWidth(id, s) : 0;
                // Las mayúsculas asoman un poco por encima de "y": no se recortan si la línea empieza dentro
                Clip c = it.clip;
                if (y >= c.y0) c.y0 = std::max(0.0f, c.y0 - f->height / 3);
                if (y < it.clip.y1 && y + f->height > it.clip.y0) text(out, *f, it.x - (j == 2 ? w / 2 : w), y, s, rgb, alpha, c);
                y += f->height;
            }
            continue;
        }
        const std::string file = string(it.t, "filename");
        const bool plain = it.t->type != "image" && !it.t->traits.count("filename");
        const bool solid = plain || lower(file).find("solid.dds") != std::string::npos;  // blanco liso
        const Image* img = solid ? nullptr : texture(file);
        if (!img && !solid) continue;
        const float w = number(it.t, "width"), h = number(it.t, "height"), zoom = number(it.t, "zoom") / 100;
        if (w <= 0 || h <= 0) continue;
        const bool tile = number(it.t, "tile") != 0;
        const float cx = number(it.t, "cropx"), cy = number(it.t, "cropy");
        // Giro (la flecha del jugador), en grados y en el sentido del reloj, alrededor de su eje
        const float turn = number(it.t, "rotateangle") * 0.01745329f, co = std::cos(turn), si = std::sin(turn);
        const float ax = number(it.t, "rotateaxisx"), ay = number(it.t, "rotateaxisy");
        // Dibujo corrido a lo ancho, que vuelve a entrar por el otro lado (la onda de la radio): rasgo nuestro, en anchos
        const float slide = it.t->traits.count("_corrida") ? number(it.t, "_corrida") : 0;
        const float grow = turn != 0 ? std::max(w, h) : 0;
        const int x0 = int(std::lround(std::max(it.clip.x0, it.x - grow))), x1 = int(std::lround(std::min(it.clip.x1, it.x + w + grow)));
        const int y0 = int(std::lround(std::max(it.clip.y0, it.y - grow))), y1 = int(std::lround(std::min(it.clip.y1, it.y + h + grow)));
        for (int y = std::max(0, y0); y < std::min(h_, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(w_, x1); ++x) {
                float c[4] = {255, 255, 255, 255};
                float u = float(x) + 0.5f - it.x, v = float(y) + 0.5f - it.y;
                if (turn != 0) {
                    const float dx = u - ax, dy = v - ay;
                    u = ax + dx * co + dy * si, v = ay - dx * si + dy * co;
                    if (u < 0 || v < 0 || u > w || v > h) continue;
                }
                if (img) {
                    u += cx, v += cy;
                    if (tile) u = std::fmod(u, float(img->width)), v = std::fmod(v, float(img->height));
                    else if (zoom > 0) u /= zoom, v /= zoom;
                    else u *= float(img->width) / w, v *= float(img->height) / h;
                    if (slide > 0 && u <= float(img->width)) u = std::fmod(u + slide * float(img->width), float(img->width));
                    if (u > float(img->width) || v > float(img->height)) continue;
                    sample(img->rgba.data(), img->width, img->height, u, v, c);
                }
                const float col[3] = {c[0] * rgb[0] / 255 * light, c[1] * rgb[1] / 255 * light, c[2] * rgb[2] / 255 * light};
                blend(&out[(size_t(y) * size_t(w_) + size_t(x)) * 4], col, c[3] / 255 * alpha, transparent_, overlay_);
            }
    }
    memo_ = false;
}

void StartMenuView::render(const State& s, std::vector<uint8_t>& out) {
    out.assign(size_t(MenuDoc::kW) * MenuDoc::kH * 4, 0);
    hits_ = {};
    const bool overlay = s.overlay && !s.plain && s.page != Page::kLogo;
    doc_.setOverlay(overlay);
    if (!overlay)
        for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    if (s.page == Page::kLogo) {
        static const char* const kFiles[kLogos] = {"interface\\loading\\loading_screen_bethsoft.dds",
            "interface\\loading\\loading_screen_bgs.dds", "interface\\loading\\loading_screen_legal.dds"};
        doc_.drawTexture(out, kFiles[std::clamp(s.logo, 0, kLogos - 1)]);
        return;
    }
    if (!slides_.empty() && !s.plain && !overlay) doc_.drawTexture(out, slides_[size_t(s.slide) % slides_.size()]);
    if (s.page == Page::kCredits) {
        // El fondo liso de credits_menu.xml, que tapa la ilustración
        for (size_t i = 0; i < out.size(); i += 4) out[i] = 8, out[i + 1] = 8, out[i + 2] = 20, out[i + 3] = 255;
        for (int i = 0; i < kCreditRows && s.first + i < int(s.items.size()); ++i) {
            const std::string line = utf8ToGameText(s.items[size_t(s.first + i)]);
            doc_.drawText(out, 7, (MenuDoc::kW - doc_.textWidth(7, line)) / 2, 60 + i * 42.0f, line);
        }
        hits_.add(0, 0, 1, 1, MenuHit::kText, 0), hits_.step = 42.0f / MenuDoc::kH;
        return;
    }
    if (s.page == Page::kNews) return news(s, out);
    // Lo que en el juego pone el código y no el XML: opacidades, filas de las listas y cuál está elegida
    const bool load = s.page == Page::kLoad, open = s.page == Page::kOptions, settings = open || s.page == Page::kSettings;
    MenuDoc::set(doc_.find("main_title"), "alpha", load || settings || s.plain ? 0.0f : 255.0f);
    saves(s);
    // Con Ajustes o Cargar abiertos, el menú principal sigue a la vista a su derecha (en plena partida no hay)
    const bool ask = s.page == Page::kConfirm;
    list("main_container", ask ? std::vector<std::string>{} : s.items, s.mainSelected(), 0, kRows, s.page == Page::kMain);
    confirm(s);
    list("settings_container", settings ? s.categories : std::vector<std::string>{}, s.category, 0, int(s.categories.size()), s.page == Page::kSettings);
    options(s);
    doc_.draw(out);
    // Lo que hace la opción elegida, debajo de su lista
    if (float r[4]; open && s.selected >= 0 && s.selected < int(s.options.size()) && !s.options[size_t(s.selected)].about.empty() && doc_.where(doc_.find("options_container"), r)) {
        const float row = doc_.lineHeight(7);
        float y = r[1] + float(kRows) * doc_.number(doc_.find("StartMenu"), "_item_height") + 14;
        for (const std::string& line : doc_.wrap(7, utf8ToGameText(s.options[size_t(s.selected)].about), r[2] - r[0] - 56)) doc_.drawText(out, 7, r[0] + 28, y, line), y += row;
    }
    collect(s);
}

// Cargar partida: lb_saveload_template (AUTO o nada, y el sitio) y los tres textos de encima con los datos de la elegida
bool MenuDoc::where(MenuTile* t, float o[4]) {
    const auto it = placed_.find(t);
    if (it == placed_.end()) return false;
    const Placed& p = it->second;
    o[0] = std::max(p.x, p.clip.x0), o[1] = std::max(p.y, p.clip.y0);
    o[2] = std::min(p.x + number(t, "width"), p.clip.x1), o[3] = std::min(p.y + number(t, "height"), p.clip.y1);
    return o[2] > o[0] && o[3] > o[1];
}

// Lo que se puede señalar. Los renglones, tan anchos como su lista
void StartMenuView::collect(const State& s) {
    const float w = MenuDoc::kW, h = MenuDoc::kH;
    const auto rows = [&](const char* name, const char* item, int kind, int from) {
        MenuTile* box = doc_.find(name);
        float b[4], r[4];
        const bool wide = doc_.where(box, b);
        int i = from;
        if (!box) return;
        for (auto& k : box->kids) {
            if (k->name != item) continue;
            if (doc_.where(k.get(), r)) hits_.add((wide ? std::min(b[0], r[0]) : r[0]) / w, r[1] / h, (wide ? std::max(b[2], r[2]) : r[2]) / w, r[3] / h, kind, i);
            ++i;
        }
    };
    const auto button = [&](const char* name, int input) {
        float r[4];
        if (MenuTile* t = doc_.find(name); t && doc_.where(t, r)) hits_.add(r[0] / w, r[1] / h, r[2] / w, r[3] / h, MenuHit::kButton, input);
    };
    const float row = doc_.number(doc_.find("StartMenu"), "_item_height") / h;
    if (s.page == Page::kMain) rows("main_container", "lb_item_hotrect", MenuHit::kRow, 0);
    if (s.page == Page::kConfirm) rows("confirm_container", "lb_item_hotrect", MenuHit::kRow, 0);
    if (s.page == Page::kSettings) rows("settings_container", "lb_item_hotrect", MenuHit::kRow, 0);
    if (s.page == Page::kLoad) {
        rows("saveload_container", "lb_saveload_template_item", MenuHit::kRow, s.first);
        if (int(s.saves.size()) > kLoadRows) hits_.step = row;
    }
    if (s.page == Page::kOptions) {
        rows("settings_container", "lb_item_hotrect", MenuHit::kTab, 0);
        for (const char* item : {"lb_toggle_template_item", "lb_meter_template_item"})
            for (auto& k : doc_.find("options_container")->kids) {
                float r[4];
                if (k->name != item || !doc_.where(k.get(), r)) continue;
                const int i = int(doc_.number(k.get(), "listindex"));
                hits_.add(r[0] / w, r[1] / h, r[2] / w, r[3] / h, MenuHit::kRow, i);
                if (i >= 0 && i < int(s.options.size()) && s.options[size_t(i)].info) continue;
                // Las flechas del valor: de la mitad hacia cada lado
                const float mid = r[0] + doc_.number(doc_.find("StartMenu"), "_center_x"), reach = doc_.number(k.get(), "user4") + 60 + (k->name[3] == 'm' ? 80 : 0);
                if (doc_.number(k.get(), "user2") < 2) hits_.add((mid - reach) / w, r[1] / h, mid / w, r[3] / h, MenuHit::kLess, i);
                if (doc_.number(k.get(), "user2") > 0) hits_.add(mid / w, r[1] / h, (mid + reach) / w, r[3] / h, MenuHit::kMore, i);
            }
        if (int(s.options.size()) > kRows) hits_.step = row;
    }
    if (s.page == Page::kOptions || s.page == Page::kSettings || s.page == Page::kLoad) button("main_back_button", 5);
    if (s.page == Page::kOptions || (s.page == Page::kLoad && !s.saves.empty())) button("main_defaults_button", 8);
}

void StartMenuView::saves(const State& s) {
    MenuTile* box = doc_.find("saveload_container");
    if (!box) return;
    const bool on = s.page == Page::kLoad;
    doc_.removeKids(box, "lb_saveload_template_item");
    MenuDoc::set(box, "_alpha", on ? 255.0f : 0.0f);
    MenuDoc::set(box, "_enabled", on ? kTrue : kFalse);
    const State::Save* at = on && s.selected < int(s.saves.size()) ? &s.saves[size_t(s.selected)] : nullptr;
    // El nombre del personaje y, con su nivel, cuándo se guardó. Sin nombre (partidas de antes), la fecha en su sitio
    const std::string who = !at ? "" : at->player.empty() ? at->when : at->player;
    const std::string level = !at ? "" : at->player.empty() ? at->level : at->level + "  -  " + at->when;
    const std::pair<const char*, const std::string*> texts[] = {{"saveload_playername", at ? &who : nullptr},
        {"saveload_playerlevel", at ? &level : nullptr}, {"saveload_playtime", at ? &at->played : nullptr}};
    for (const auto& t : texts) {
        MenuDoc::set(doc_.find(t.first), "visible", t.second ? kTrue : kFalse);
        MenuDoc::set(doc_.find(t.first), "string", t.second ? utf8ToGameText(*t.second) : std::string());
    }
    // La foto: el sitio lo da el menú (encima del nombre) y el tamaño, el código
    MenuTile* photo = doc_.find("saveload_screenshot");
    const bool seen = at && s.picture && !s.picture->rgba.empty();
    MenuDoc::set(photo, "visible", seen ? kTrue : kFalse);
    if (seen) {
        doc_.putTexture("f3quest_partida", s.picture->width, s.picture->height, s.picture->rgba);
        MenuDoc::set(photo, "filename", std::string("f3quest_partida"));
        MenuDoc::set(photo, "zoom", 100 * kPhotoW / float(s.picture->width));
        MenuDoc::set(photo, "width", kPhotoW);
        MenuDoc::set(photo, "height", kPhotoW * float(s.picture->height) / float(s.picture->width));
    }
    if (!on) return;
    const float row = doc_.number(doc_.find("StartMenu"), "_item_height");
    const int shown = std::min(kLoadRows, int(s.saves.size()) - s.first);
    MenuDoc::set(box, "height", float(kLoadRows) * row);
    MenuDoc::set(box, "_highlight_y", float(s.selected - s.first) * row);
    MenuDoc::set(box, "_selected_height", row);
    MenuDoc::set(box, "_scroll_delta", row);
    MenuTile* bar = box->find("lb_scrollbar");
    MenuDoc::set(bar, "_number_of_items", float(s.saves.size()));
    MenuDoc::set(bar, "_number_of_visible_items", float(kLoadRows));
    MenuDoc::set(bar, "_current_value", float(s.first));
    for (int i = 0; i < shown; ++i) {
        MenuTile* t = doc_.instance("lb_saveload_template", box);
        if (!t) break;
        MenuDoc::set(t, "user0", utf8ToGameText(s.saves[size_t(s.first + i)].prefix));
        MenuDoc::set(t, "user1", utf8ToGameText(s.saves[size_t(s.first + i)].place));
        MenuDoc::set(t, "visible", kTrue);
        MenuDoc::set(t, "_y", float(s.first + i) * row);  // la barra ya resta lo desplazado
        MenuDoc::set(t, "height", row);
        MenuDoc::set(t, "listindex", float(i));
        MenuDoc::set(t, "_selected", s.first + i == s.selected ? kTrue : kFalse);
    }
}

// El cuadro de confirmar del menú: las respuestas en el sitio del menú principal y, a su izquierda, la pregunta y el aviso
void StartMenuView::confirm(const State& s) {
    const bool on = s.page == Page::kConfirm;
    list("confirm_container", on ? s.items : std::vector<std::string>{}, s.selected, 0, kRows, on);
    MenuTile *box = doc_.find("confirm_container"), *main = doc_.find("main_container");
    if (!on || !box || !main) return;
    // Sitio y ancho, que en el juego pone el código
    const float w = doc_.number(main, "width"), h = doc_.number(box, "height");
    MenuDoc::set(box, "width", w);
    MenuDoc::set(box, "x", doc_.number(main, "x"));
    MenuDoc::set(box, "y", (float(MenuDoc::kH) - h) / 2);
    MenuDoc::set(box, "clipwindow", kFalse);  // los textos van fuera de la lista, y en el juego solo se recorta lo que lleva clips
    const std::string warning = utf8ToGameText(s.warning);
    MenuDoc::set(box->find("confirm_question"), "string", utf8ToGameText(s.question));
    MenuDoc::set(box->find("confirm_warning"), "string", warning);
    // El aviso, acabando donde la pregunta: el del menú empieza donde ella y, más largo, se saldría por la derecha
    MenuDoc::set(box->find("confirm_warning"), "x", -20 - doc_.textWidth(7, warning));
}

// Novedades: a la izquierda, qué hay; a la derecha, el Vertibird y cómo se pone; abajo, la felicitación
void StartMenuView::news(const State& s, std::vector<uint8_t>& out) {
    constexpr float kLeft = 70, kTop = 160, kHalf = 520, kRight = 1280 - 70 - float(kNewsW);
    for (size_t i = 0; i < out.size(); i += 4) out[i] = 8, out[i + 1] = 8, out[i + 2] = 20, out[i + 3] = 255;
    const auto middle = [&](int font, float y, const std::string& t) { doc_.drawText(out, font, (MenuDoc::kW - doc_.textWidth(font, t)) / 2, y, t); };
    const auto rule = [&](float x0, float x1, float y) {
        for (int j = int(y); j < int(y) + 2; ++j)
            for (int x = int(x0); x < int(x1); ++x) {
                static constexpr uint8_t kInk[3] = {120, 153, 99};
                std::copy(kInk, kInk + 3, &out[size_t(j * MenuDoc::kW + x) * 4]);
            }
    };
    middle(2, 60, utf8ToGameText(kNewsTitle));
    rule(kLeft, MenuDoc::kW - kLeft, 128);
    const float row = 34;
    float y = kTop;
    for (const NewsItem& n : kNewsItems) {
        doc_.drawText(out, 2, kLeft, y, utf8ToGameText(n.what)), y += 40;
        for (const std::string& line : doc_.wrap(7, utf8ToGameText(n.more), kHalf)) doc_.drawText(out, 7, kLeft, y, line), y += row;
        y += 22;
    }
    y = kTop;
    if (const Image* im = s.picture.get(); im && im->width == kNewsW && im->height == kNewsH && !im->rgba.empty()) {
        for (int j = 0; j < kNewsH; ++j) std::copy_n(&im->rgba[size_t(j * kNewsW) * 4], size_t(kNewsW) * 4, &out[(size_t(y) + size_t(j)) * MenuDoc::kW * 4 + size_t(kRight) * 4]);
        rule(kRight, kRight + kNewsW, y - 2), rule(kRight, kRight + kNewsW, y + kNewsH);
        y += kNewsH + 22;
    }
    doc_.drawText(out, 2, kRight, y, utf8ToGameText(kNewsHow)), y += 42;
    for (const char* step : kNewsSteps)
        for (const std::string& line : doc_.wrap(7, utf8ToGameText(step), kNewsW)) doc_.drawText(out, 7, kRight, y, line), y += row;
    if (s.greet) {
        rule(kLeft, MenuDoc::kW - kLeft, 742);
        middle(2, 762, utf8ToGameText(kNewsGreeting));
        middle(7, 808, utf8ToGameText(kNewsWish));
    }
    rule(kLeft, MenuDoc::kW - kLeft, 852);
    middle(2, 878, "OK");
    hits_.add(0.35f, 0.89f, 0.65f, 0.98f, MenuHit::kRow, 0);
}

// Llena una de las listas del menú con renglones de texto; vacía, la esconde
void StartMenuView::list(const char* name, const std::vector<std::string>& items, int selected, int first, int rows, bool enabled) {
    MenuTile* box = doc_.find(name);
    if (!box) return;
    doc_.removeKids(box, "lb_item_hotrect");
    MenuDoc::set(box, "_alpha", items.empty() ? 0.0f : 255.0f);
    MenuDoc::set(box, "_enabled", enabled ? kTrue : kFalse);
    if (items.empty()) return;
    const float row = doc_.number(doc_.find("StartMenu"), "_item_height");
    const int shown = std::min(rows, int(items.size()) - first);
    MenuDoc::set(box, "_number_of_visible_items", float(shown));
    MenuDoc::set(box, "height", float(shown) * row);
    MenuDoc::set(box, "_highlight_y", float(selected - first) * row);
    MenuDoc::set(box, "_selected_height", row);
    MenuDoc::set(box->find("lb_scrollbar"), "_number_of_items", float(shown));
    MenuDoc::set(box->find("lb_scrollbar"), "_current_value", 0.0f);
    MenuDoc::set(box->find("lb_scrollbar"), "visible", int(items.size()) > shown ? kTrue : kFalse);
    for (int i = 0; i < shown; ++i) {
        MenuTile* t = doc_.instance("lb_item_template", box);
        if (!t) break;
        MenuDoc::set(t, "string", utf8ToGameText(items[size_t(first + i)]));
        MenuDoc::set(t, "_y", float(i) * row);
        MenuDoc::set(t, "listindex", float(i));
        MenuDoc::set(t, "_selected", first + i == selected ? kTrue : kFalse);
    }
}

// Las filas de un apartado de Ajustes, con las plantillas de barra y de valor con flechas del menú
void StartMenuView::options(const State& s) {
    MenuTile *menu = doc_.find("StartMenu"), *box = doc_.find("options_container");
    if (!menu || !box) return;
    const bool on = s.page == Page::kOptions;
    for (const char* n : {"lb_meter_template_item", "lb_toggle_template_item"}) doc_.removeKids(box, n);
    MenuDoc::set(box, "_alpha", on ? 255.0f : 0.0f);
    MenuDoc::set(box, "_enabled", on ? kTrue : kFalse);
    const bool any = on || s.page == Page::kSettings || s.page == Page::kLoad;
    MenuDoc::set(doc_.find("main_defaults_button"), "user0", kTrue);
    MenuDoc::set(doc_.find("main_defaults_button"), "_target", s.page == Page::kLoad ? kTrue : kFalse);  // hay una elegida
    MenuDoc::set(menu, "user5", any ? kTrue : kFalse);  // con mando: los botones, con su dibujo
    MenuDoc::set(doc_.find("main_back_button"), "_alpha", any ? 255.0f : 0.0f);
    MenuDoc::set(doc_.find("main_defaults_button"), "string", utf8ToGameText(s.page == Page::kLoad ? "Delete" : "Defaults"));
    MenuDoc::set(doc_.find("main_back_button"), "string", utf8ToGameText("Back"));
    for (const char* n : {"main_defaults_button", "main_back_button"})
        if (MenuTile* b = doc_.find(n)) MenuDoc::set(b->find("xbox_button"), "_360controller", kTrue);
    if (!on) return;
    // Centro de los valores de cada apartado: user1 a user4 del propio menú
    MenuDoc::set(menu, "_center_x", doc_.number(menu, "user" + std::to_string(std::clamp(s.category, 0, 3) + 1)) - (s.selected < int(s.options.size()) && s.options.back().info ? 14.0f : 0.0f));  // los gestos son textos largos
    const float row = doc_.number(menu, "_item_height");
    MenuDoc::set(box, "height", float(kRows) * row);
    const int first = s.optionFirst >= 0 ? s.optionFirst : std::max(0, s.selected - kRows + 1);
    MenuDoc::set(box, "_highlight_y", float(s.selected - first) * row);
    MenuDoc::set(box, "_selected_height", row);
    MenuDoc::set(box->find("lb_scrollbar"), "_number_of_items", float(s.options.size()));
    MenuDoc::set(box->find("lb_scrollbar"), "_current_value", 0.0f);
    MenuDoc::set(box->find("lb_scrollbar"), "visible", kFalse);
    for (size_t i = size_t(first); i < s.options.size() && i < size_t(first + kRows); ++i) {
        const OptionRow& o = s.options[i];
        MenuTile* t = doc_.instance(o.meter ? "lb_meter_template" : "lb_toggle_template", box);
        if (!t) break;
        MenuDoc::set(t, "string", utf8ToGameText(o.label));
        MenuDoc::set(t, "_y", float(int(i) - first) * row);
        MenuDoc::set(t, "height", row);
        MenuDoc::set(t, "listindex", float(i));
        MenuDoc::set(t, "mouseover", int(i) == s.selected && !o.info ? kTrue : kFalse);  // las flechas, solo en la elegida
        MenuDoc::set(t, "user2", o.less && o.more ? 1.0f : o.less ? 0.0f : 2.0f);
        if (o.meter) MenuDoc::set(t, "user3", 20.0f), MenuDoc::set(t, "user0", std::round(o.amount * 20));
        else {
            const std::string value = utf8ToGameText(o.value);
            MenuDoc::set(t, "user0", value);
            // Hueco hasta las flechas: el de la plantilla, o más si el valor es largo (las pisaría)
            MenuDoc::set(t, "user4", std::max(45.0f, std::ceil(doc_.textWidth(7, value) / 2) + 8));
        }
    }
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
