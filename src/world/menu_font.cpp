#include "world/menu_font.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace f3 {
namespace {

// Trazos de las letras que no se parecen a ninguna latina. Cada trazo es una lista de puntos x y en tanto por ciento, del palo
// izquierdo al derecho y de lo alto de la letra a la línea base; '~' redondea la esquina y ';' levanta el lápiz.
struct Shape { uint8_t code; const char* strokes; };
const Shape kUpper[] = {
    {0xC1, "92 0 0 0 0 100 ~100 100 ~100 45 0 45"},                        // Б
    {0xC3, "95 0 0 0 0 100"},                                              // Г
    {0xC4, "-4 118 -4 100 104 100 104 118; 16 100 ~28 60 ~32 0 86 0 86 100"},  // Д
    {0xC6, "50 0 50 100; 0 0 50 50 0 100; 100 0 50 50 100 100"},           // Ж
    {0xC7, "0 20 ~0 0 ~95 0 ~95 47 40 47; 60 47 ~100 47 ~100 100 ~0 100 0 80"},  // З
    {0xC8, "0 0 0 100 100 0 100 100"},                                     // И
    {0xC9, "0 0 0 100 100 0 100 100; 25 -34 ~32 -19 ~68 -19 75 -34"},      // Й
    {0xCB, "0 100 ~18 100 ~28 60 ~30 0 100 0 100 100"},                    // Л
    {0xCF, "0 100 0 0 100 0 100 100"},                                     // П
    {0xD4, "50 -4 50 104; 50 17 ~100 17 ~100 80 ~0 80 ~0 17 50 17"},       // Ф
    {0xD6, "0 0 0 100 106 100 106 120; 86 0 86 100"},                      // Ц
    {0xD7, "0 0 ~0 56 100 56; 100 0 100 100"},                             // Ч
    {0xD8, "0 0 0 100 100 100 100 0; 50 0 50 100"},                        // Ш
    {0xD9, "0 0 0 100 108 100 108 120; 46 0 46 100; 92 0 92 100"},         // Щ
    {0xDA, "-6 0 24 0 24 100 ~100 100 ~100 45 24 45"},                     // Ъ
    {0xDB, "0 0 0 100 ~64 100 ~64 45 0 45; 104 0 104 100"},                // Ы
    {0xDC, "0 0 0 100 ~100 100 ~100 45 0 45"},                             // Ь
    {0xDD, "0 20 ~0 0 ~100 0 ~100 100 ~0 100 0 80; 40 49 100 49"},         // Э
    {0xDE, "0 0 0 100; 0 50 42 50; 70 0 ~100 0 ~100 100 ~42 100 ~42 0 70 0"},  // Ю
    {0xDF, "100 100 100 0 ~0 0 ~0 54 100 54; 48 54 0 100"},                // Я
    {0xA8, "95 0 0 0 0 100 95 100; 0 48 85 48; 28 -28 28 -28; 72 -28 72 -28"},  // Ё
    {0xAA, "100 20 ~100 0 ~0 0 ~0 100 ~100 100 100 80; 60 49 0 49"},       // Є
    {0xAF, "25 0 75 0; 50 0 50 100; 25 100 75 100; 28 -28 28 -28; 72 -28 72 -28"},  // Ї
    {0xA5, "0 100 0 0 95 0 95 -20"},                                       // Ґ
};
const Shape kLower[] = {
    {0xE1, "50 0 ~100 0 ~100 100 ~0 100 ~0 0 50 0; 0 60 ~0 -42 92 -42"},   // б
    {0xE2, "0 0 0 100 ~100 100 ~100 48 0 48; 0 0 ~88 0 ~88 48 60 48"},     // в
    {0xEA, "0 0 0 100; 95 0 18 50 100 100; 0 50 18 50"},                   // к
    {0xEC, "0 100 0 0 50 70 100 0 100 100"},                               // м
    {0xED, "0 0 0 100; 100 0 100 100; 0 50 100 50"},                       // н
    {0xF2, "0 0 100 0; 50 0 50 100"},                                      // т
    {0xF4, "50 -42 50 138; 50 0 ~100 0 ~100 100 ~0 100 ~0 0 50 0"},        // ф
    {0xB8, "0 52 100 52 ~100 0 ~0 0 ~0 100 92 100; 28 -38 28 -38; 72 -38 72 -38"},  // ё
    {0xBF, "25 0 50 0 50 100; 25 100 75 100; 28 -38 28 -38; 72 -38 72 -38"},  // ї
    {0xB4, "0 100 0 0 95 0 95 -28"},                                       // ґ
};
// Las que son como una latina
const struct { uint8_t code; char as; } kSame[] = {
    {0xC0, 'A'}, {0xC2, 'B'}, {0xC5, 'E'}, {0xCA, 'K'}, {0xCC, 'M'}, {0xCD, 'H'}, {0xCE, 'O'}, {0xD0, 'P'}, {0xD1, 'C'}, {0xD2, 'T'},
    {0xD3, 'Y'}, {0xD5, 'X'}, {0xE0, 'a'}, {0xE5, 'e'}, {0xEE, 'o'}, {0xF0, 'p'}, {0xF1, 'c'}, {0xF3, 'y'}, {0xF5, 'x'}, {0xB2, 'I'},
    {0xB3, 'i'}, {0xA1, 'Y'}, {0xA2, 'y'}, {0xB9, 'N'}, {0xA3, 'J'}, {0xBC, 'j'}, {0xBD, 'S'}, {0xBE, 's'}};

struct Point { float x, y; };
using Stroke = std::vector<Point>;

// Palos izquierdo y derecho, lo alto y la línea base (centros de trazo, en texels)
struct Frame { float left, right, top, base; };

std::vector<Stroke> trace(const char* s, const Frame& f) {
    struct Corner { Point p; bool round; };
    std::vector<Stroke> out;
    std::vector<Corner> line;
    auto finish = [&]() {
        Stroke k;
        for (size_t i = 0; i < line.size(); ++i) {
            const Point p = line[i].p;
            if (!line[i].round || i == 0 || i + 1 == line.size()) {
                k.push_back(p);
                continue;
            }
            // Esquina redonda: una curva entre un punto de cada lado
            const Point a = line[i - 1].p, b = line[i + 1].p;
            const float la = std::hypot(a.x - p.x, a.y - p.y), lb = std::hypot(b.x - p.x, b.y - p.y);
            const float r = std::min({la * 0.5f, lb * 0.5f, (f.right - f.left) * 0.42f});
            const Point from{p.x + (a.x - p.x) * r / std::max(la, 1e-3f), p.y + (a.y - p.y) * r / std::max(la, 1e-3f)};
            const Point to{p.x + (b.x - p.x) * r / std::max(lb, 1e-3f), p.y + (b.y - p.y) * r / std::max(lb, 1e-3f)};
            for (int n = 0; n <= 6; ++n) {
                const float t = float(n) / 6, q = 1 - t;
                k.push_back({q * q * from.x + 2 * q * t * p.x + t * t * to.x, q * q * from.y + 2 * q * t * p.y + t * t * to.y});
            }
        }
        if (!k.empty()) out.push_back(std::move(k));
        line.clear();
    };
    while (*s) {
        if (*s == ' ') { ++s; continue; }
        if (*s == ';') { finish(), ++s; continue; }
        const bool round = *s == '~';
        if (round) ++s;
        char* e;
        const float x = std::strtof(s, &e), y = std::strtof(e, &e);
        if (e == s) break;
        s = e;
        line.push_back({{f.left + (f.right - f.left) * x / 100, f.top + (f.base - f.top) * y / 100}, round});
    }
    finish();
    return out;
}

float distance(const std::vector<Stroke>& strokes, float x, float y) {
    float best = 1e9f;
    for (const Stroke& s : strokes)
        for (size_t i = 0; i < s.size(); ++i) {
            const Point a = s[i], b = s[std::min(i + 1, s.size() - 1)];
            const float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
            const float t = l > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / l, 0.0f, 1.0f) : 0;
            best = std::min(best, std::hypot(x - a.x - dx * t, y - a.y - dy * t));
        }
    return best;
}

// Una letra de la fuente, en texels
struct Cut {
    const MenuFont& f;
    int x0, y0, x1, y1;
    Cut(const MenuFont& font, const FontGlyph& g)
        : f(font), x0(int(std::lround(g.u0 * float(font.w)))), y0(int(std::lround(g.v0 * float(font.h)))),
          x1(int(std::lround(g.u1 * float(font.w)))), y1(int(std::lround(g.v1 * float(font.h)))) {}
    bool ok() const { return x0 >= 0 && y0 >= 0 && x1 <= f.w && y1 <= f.h && x1 - x0 > 2 && y1 - y0 > 4; }
    const uint8_t* at(int x, int y) const { return &f.px[(size_t(y) * size_t(f.w) + size_t(x)) * 4]; }
    int alpha(int x, int y) const { return x < x0 || x >= x1 || y < y0 || y >= y1 ? 0 : at(x, y)[3]; }
    int peak() const {
        int m = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) m = std::max(m, alpha(x, y));
        return m;
    }
};

// Tramo macizo de una fila [a, b): el primero o el último
bool stem(const Cut& c, int y, int solid, bool last, float& a, float& b) {
    bool found = false;
    for (int x = c.x0; x < c.x1;) {
        if (c.alpha(x, y) < solid) { ++x; continue; }
        int e = x;
        while (e < c.x1 && c.alpha(e, y) >= solid) ++e;
        if (!found || last) a = float(x), b = float(e);
        found = true;
        x = e;
    }
    return found;
}

// Filas macizas [a, b) de una letra
bool rows(const Cut& c, int solid, float& a, float& b) {
    int first = -1, last = -1;
    for (int y = c.y0; y < c.y1; ++y)
        for (int x = c.x0; x < c.x1; ++x)
            if (c.alpha(x, y) >= solid) {
                if (first < 0) first = y;
                last = y;
            }
    a = float(first), b = float(last + 1);
    return first >= 0;
}

float advance(const FontGlyph& g) { return g.left + g.w + g.right; }

}  // namespace

bool hasCyrillic(const MenuFont& f) {
    constexpr struct { uint8_t code; char latin; } kPairs[] = {{0xC0, 'A'}, {0xC5, 'E'}, {0xCE, 'O'}, {0xD1, 'C'}, {0xD3, 'Y'}};
    int same = 0;
    for (const auto& p : kPairs) {
        const FontGlyph &c = f.g[p.code], &l = f.g[uint8_t(p.latin)];
        if (c.w <= 0 || c.h <= 0 || l.h <= 0) return false;
        same += std::fabs(c.ascent - l.ascent) < l.ascent * 0.1f;
    }
    return same >= 4;
}

bool addCyrillic(MenuFont& f) {
    // Medidas: el grosor, los palos y el alto de la H, y los de la n (el alto, de la x) para las minúsculas
    const FontGlyph H = f.g['H'], n = f.g['n'], xg = f.g['x'];
    const Cut cH(f, H), cn(f, n), cx(f, xg);
    if (!cH.ok() || !cn.ok() || !cx.ok() || H.w <= 0 || H.h <= 0) return false;
    const int solid = std::max(1, cH.peak() / 2);
    float a, b, c, d, top, bottom;
    const int row = cH.y0 + (cH.y1 - cH.y0) * 3 / 10;
    if (!stem(cH, row, solid, false, a, b) || !stem(cH, row, solid, true, c, d) || c <= a || !rows(cH, solid, top, bottom)) return false;
    const float thick = b - a;
    const Frame upper{(a + b) / 2, (c + d) / 2, top + thick / 2, bottom - thick / 2};
    const float sx = float(cH.x1 - cH.x0) / H.w, sy = float(cH.y1 - cH.y0) / H.h;  // texels por punto

    float e, g, p, q, xTop, xBottom, nTop, nBottom;
    if (!stem(cn, cn.y0 + (cn.y1 - cn.y0) * 7 / 10, solid, false, e, g) || !stem(cn, cn.y0 + (cn.y1 - cn.y0) * 7 / 10, solid, true, p, q) ||
        p <= e || !rows(cx, solid, xTop, xBottom) || !rows(cn, solid, nTop, nBottom))
        return false;
    const Frame lower{(e + g) / 2, (p + q) / 2, nBottom - (xBottom - xTop) + thick / 2, nBottom - thick / 2};

    // Perfil del trazo: macizo hasta la mitad del grosor, y de ahí en adelante el resplandor que tiene el palo izquierdo de la H a esa
    // distancia de su centro. Así sale igual que el resto, con resplandor o sin él
    const int ia = int(a), ib = int(b);
    int core = ia;
    for (int x = ia; x < ib; ++x) core = cH.alpha(x, row) > cH.alpha(core, row) ? x : core;
    const float full = float(cH.alpha(core, row)), halo = float(std::min(cH.alpha(ia - 2, row), solid - 1));
    float cover = 0, centre = 0;  // grosor y centro, contando los bordes suavizados
    for (int x = ia - 1; x <= ib; ++x) {
        const float k = std::clamp((float(cH.alpha(x, row)) - halo) / (full - halo), 0.0f, 1.0f);
        cover += k, centre += k * (float(x) + 0.5f);
    }
    centre /= cover;
    const float half = std::max(cover, 1.4f) / 2;
    const int reach = std::max(2, int(std::ceil(centre - float(cH.x0))) + 1);
    std::vector<float> glow;  // opacidad a cada texel del centro
    for (int k = 0; k <= reach + 1; ++k) {
        const float x = centre - float(k) - 0.5f;
        const int xi = int(std::floor(x));
        glow.push_back(float(cH.alpha(xi, row)) * (float(xi + 1) - x) + float(cH.alpha(xi + 1, row)) * (x - float(xi)));
    }
    uint8_t tone[3];
    std::memcpy(tone, cH.at(core, row), 3);
    auto profile = [&](float dist, uint8_t out[4]) {
        const size_t k = std::min(size_t(dist), glow.size() - 1), next = std::min(k + 1, glow.size() - 1);
        const float t = std::min(dist - float(k), 1.0f), far = glow[k] * (1 - t) + glow[next] * t;
        // En el borde, el resplandor justo de fuera: lo de dentro es el propio palo
        const float outside = dist < half + 1 ? std::min(far, halo) : far, solidity = std::clamp(half + 0.5f - dist, 0.0f, 1.0f);
        std::memcpy(out, tone, 3);
        out[3] = uint8_t(std::lround(outside + (full - outside) * solidity));
    };

    for (const auto& s : kSame) f.g[s.code] = f.g[uint8_t(s.as)];

    // Las demás, en filas nuevas debajo de la textura
    const int oldH = f.h;
    int penX = 0, penY = oldH, rowH = 0;
    const bool mono = std::fabs(advance(f.g['i']) - advance(f.g['m'])) < 1;
    auto draw = [&](uint8_t code, const char* strokes, const Frame& from, const Cut& cut, const FontGlyph& like) {
        Frame fr = from;
        // Las anchas, más anchas si la fuente no es de ancho fijo
        const bool wide = std::strchr("\xC6\xD4\xD8\xD9\xDB\xDE\xE6\xF4\xF8\xF9\xFB\xFE", char(code)) != nullptr;
        const float extra = wide && !mono ? (fr.right - fr.left) * 0.4f : 0;
        fr.right += extra;
        const std::vector<Stroke> lines = trace(strokes, fr);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const Stroke& s : lines)
            for (const Point& pt : s) x0 = std::min(x0, pt.x), x1 = std::max(x1, pt.x), y0 = std::min(y0, pt.y), y1 = std::max(y1, pt.y);
        const int bx = int(std::floor(x0)) - reach, by = int(std::floor(y0)) - reach;
        const int w = int(std::ceil(x1)) + reach - bx, h = int(std::ceil(y1)) + reach - by;
        if (w > f.w) return;
        if (penX + w > f.w) penX = 0, penY += rowH, rowH = 0;
        if (penY + h > f.h) f.h = penY + h, f.px.resize(size_t(f.w) * size_t(f.h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                profile(distance(lines, float(bx + x) + 0.5f, float(by + y) + 0.5f), &f.px[(size_t(penY + y) * size_t(f.w) + size_t(penX + x)) * 4]);
        FontGlyph& o = f.g[code];
        // v, de momento en texels: el alto de la textura aún puede crecer
        o.u0 = float(penX) / float(f.w), o.u1 = float(penX + w) / float(f.w), o.v0 = float(penY), o.v1 = float(penY + h);
        o.w = float(w) / sx, o.h = float(h) / sy;
        o.left = like.left + float(bx - cut.x0) / sx;
        o.right = advance(like) + extra / sx - o.left - o.w;
        o.ascent = like.ascent + float(cut.y0 - by) / sy;
        penX += w, rowH = std::max(rowH, h);
    };
    bool fresh[256] = {};
    for (const Shape& s : kUpper) {
        draw(s.code, s.strokes, upper, cH, H), fresh[s.code] = true;
        // La minúscula es igual, a su tamaño, si no tiene forma propia
        const uint8_t small = s.code >= 0xC0 ? uint8_t(s.code + 0x20) : s.code == 0xAA ? 0xBA : 0;
        const bool own = std::any_of(std::begin(kLower), std::end(kLower), [&](const Shape& l) { return l.code == small; });
        if (small && !own) draw(small, s.strokes, lower, cn, n), fresh[small] = true;
    }
    for (const Shape& s : kLower) draw(s.code, s.strokes, lower, cn, n), fresh[s.code] = true;
    for (int i = 0; i < 256; ++i) {
        const float k = fresh[i] ? 1 / float(f.h) : float(oldH) / float(f.h);
        f.g[i].v0 *= k, f.g[i].v1 *= k;
    }
    return true;
}

}  // namespace f3
