#include "world/menu_font.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace f3 {
namespace {

// Trazos de las letras que no se parecen a ninguna latina. Cada trazo es una lista de puntos x y en tanto por ciento, del palo
// izquierdo al derecho y de lo alto de la letra a la línea base; '~' redondea la esquina, ';' levanta el lápiz y '!'
// afina el trazo, como el palo de en medio de la m o los puntos de la Ё.
struct Shape { uint8_t code; const char* strokes; };
const Shape kUpper[] = {
    {0xC1, "92 0 0 0 0 100 ~100 100 ~100 45 0 45"},                        // Б
    {0xC3, "95 0 0 0 0 100"},                                              // Г
    {0xC4, "-4 118 -4 100 104 100 104 118; 16 100 ~28 60 ~32 0 86 0 86 100"},  // Д
    {0xC6, "!50 0 50 100; 0 0 50 50 0 100; 100 0 50 50 100 100"},           // Ж
    {0xC7, "0 20 ~0 0 ~95 0 ~95 47 40 47; 60 47 ~100 47 ~100 100 ~0 100 0 80"},  // З
    {0xC8, "0 0 0 100 100 0 100 100"},                                     // И
    {0xC9, "0 0 0 100 100 0 100 100; !25 -34 ~32 -19 ~68 -19 75 -34"},      // Й
    {0xCB, "0 100 ~18 100 ~28 60 ~30 0 100 0 100 100"},                    // Л
    {0xCF, "0 100 0 0 100 0 100 100"},                                     // П
    {0xD4, "!50 -4 50 104; 50 17 ~100 17 ~100 80 ~0 80 ~0 17 50 17"},       // Ф
    {0xD6, "0 0 0 100 106 100 106 120; 86 0 86 100"},                      // Ц
    {0xD7, "0 0 ~0 56 100 56; 100 0 100 100"},                             // Ч
    {0xD8, "0 0 0 100 100 100 100 0; !50 0 50 100"},                        // Ш
    {0xD9, "0 0 0 100 112 100 112 120; !50 0 50 100; 100 0 100 100"},         // Щ
    {0xDA, "-6 0 24 0 24 100 ~100 100 ~100 45 24 45"},                     // Ъ
    {0xDB, "0 0 0 100 ~64 100 ~64 45 0 45; 104 0 104 100"},                // Ы
    {0xDC, "0 0 0 100 ~100 100 ~100 45 0 45"},                             // Ь
    {0xDD, "0 20 ~0 0 ~100 0 ~100 100 ~0 100 0 80; 40 49 100 49"},         // Э
    {0xDE, "0 0 0 100; 0 50 42 50; 70 0 ~100 0 ~100 100 ~42 100 ~42 0 70 0"},  // Ю
    {0xDF, "100 100 100 0 ~0 0 ~0 54 100 54; 48 54 0 100"},                // Я
    {0xA8, "95 0 0 0 0 100 95 100; 0 48 85 48; !28 -28 28 -28; !72 -28 72 -28"},  // Ё
    {0xAA, "100 20 ~100 0 ~0 0 ~0 100 ~100 100 100 80; 60 49 0 49"},       // Є
    {0xAF, "25 0 75 0; 50 0 50 100; 25 100 75 100; !28 -28 28 -28; !72 -28 72 -28"},  // Ї
    {0xA5, "0 100 0 0 95 0 95 -20"},                                       // Ґ
};
const Shape kLower[] = {
    {0xE1, "50 0 ~100 0 ~100 100 ~0 100 ~0 0 50 0; 0 60 ~0 -42 92 -42"},   // б
    {0xE2, "0 0 0 100 ~100 100 ~100 48 0 48; 0 0 ~88 0 ~88 48 60 48"},     // в
    {0xEA, "0 0 0 100; 95 0 18 50 100 100; 0 50 18 50"},                   // к
    {0xEC, "0 0 0 100; 100 0 100 100; !0 0 50 70 100 0"},                   // м
    {0xED, "0 0 0 100; 100 0 100 100; 0 50 100 50"},                       // н
    {0xF2, "0 0 100 0; 50 0 50 100"},                                      // т
    {0xF4, "!50 -42 50 138; 50 0 ~100 0 ~100 100 ~0 100 ~0 0 50 0"},        // ф
    {0xB8, "0 52 100 52 ~100 0 ~0 0 ~0 100 92 100; !28 -38 28 -38; !72 -38 72 -38"},  // ё
    {0xBF, "25 0 50 0 50 100; 25 100 75 100; !28 -38 28 -38; !72 -38 72 -38"},  // ї
    {0xB4, "0 100 0 0 95 0 95 -28"},                                       // ґ
};
// Las que son como una latina
const struct { uint8_t code; char as; } kSame[] = {
    {0xC0, 'A'}, {0xC2, 'B'}, {0xC5, 'E'}, {0xCA, 'K'}, {0xCC, 'M'}, {0xCD, 'H'}, {0xCE, 'O'}, {0xD0, 'P'}, {0xD1, 'C'}, {0xD2, 'T'},
    {0xD3, 'Y'}, {0xD5, 'X'}, {0xE0, 'a'}, {0xE5, 'e'}, {0xEE, 'o'}, {0xF0, 'p'}, {0xF1, 'c'}, {0xF3, 'y'}, {0xF5, 'x'}, {0xB2, 'I'},
    {0xB3, 'i'}, {0xA1, 'Y'}, {0xA2, 'y'}, {0xB9, 'N'}, {0xA3, 'J'}, {0xBC, 'j'}, {0xBD, 'S'}, {0xBE, 's'}};

struct Point { float x, y; bool square; };  // square: aquí el trazo acaba o dobla en ángulo recto, no en curva
struct Stroke { std::vector<Point> p; bool thin = false; };

// Palos izquierdo y derecho, lo alto y la línea base (centros de trazo, en texels)
struct Frame { float left, right, top, base; };

std::vector<Stroke> trace(const char* s, const Frame& f) {
    struct Corner { Point p; bool round; };
    std::vector<Stroke> out;
    std::vector<Corner> line;
    bool thin = false;
    auto finish = [&]() {
        Stroke k;
        k.thin = thin, thin = false;
        for (size_t i = 0; i < line.size(); ++i) {
            const Point p = line[i].p;
            if (!line[i].round || i == 0 || i + 1 == line.size()) {
                k.p.push_back(p);
                continue;
            }
            // Esquina redonda: una curva entre un punto de cada lado
            const Point a = line[i - 1].p, b = line[i + 1].p;
            const float la = std::hypot(a.x - p.x, a.y - p.y), lb = std::hypot(b.x - p.x, b.y - p.y);
            const float r = std::min({la * 0.5f, lb * 0.5f, (f.right - f.left) * 0.42f});
            const Point from{p.x + (a.x - p.x) * r / std::max(la, 1e-3f), p.y + (a.y - p.y) * r / std::max(la, 1e-3f), false};
            const Point to{p.x + (b.x - p.x) * r / std::max(lb, 1e-3f), p.y + (b.y - p.y) * r / std::max(lb, 1e-3f), false};
            for (int n = 0; n <= 6; ++n) {
                const float t = float(n) / 6, q = 1 - t;
                k.p.push_back({q * q * from.x + 2 * q * t * p.x + t * t * to.x, q * q * from.y + 2 * q * t * p.y + t * t * to.y, false});
            }
        }
        if (!k.p.empty()) out.push_back(std::move(k));
        line.clear();
    };
    // Cada punto, a un número entero de texels del palo izquierdo o de lo alto: los palos salen igual de nítidos que los de la fuente
    auto place = [](float from, float to, float percent) {
        const float d = (to - from) * percent / 100;
        return percent == 100 ? to : from + std::round(d);
    };
    while (*s) {
        if (*s == ' ') { ++s; continue; }
        if (*s == ';') { finish(), ++s; continue; }
        if (*s == '!') { thin = true, ++s; continue; }
        const bool round = *s == '~';
        if (round) ++s;
        char* e;
        const float x = std::strtof(s, &e), y = std::strtof(e, &e);
        if (e == s) break;
        s = e;
        line.push_back({{place(f.left, f.right, x), place(f.top, f.base, y), !round}, round});
    }
    finish();
    return out;
}

// Opacidad de un trazo según la distancia a su centro
struct Profile {
    static constexpr int kSteps = 16;  // por texel: con menos se emborrona el borde
    std::vector<float> a;
    float half = 0;  // medio grosor
    float at(float d) const {
        const size_t k = size_t(std::lround(d * kSteps));
        return k < a.size() ? a[k] : 0;
    }
};

// Opacidad de la letra en un punto: la del trazo que más tapa, y encima el resplandor del que haya enfrente (así se
// llenan los huecos de los títulos grandes). Los palos y los trazos horizontales no miden lo mismo en todas las fuentes
float opacity(const std::vector<Stroke>& strokes, const Profile& stem, const Profile& bar, float x, float y) {
    struct Hit { float a, x, y; };  // opacidad y el punto del trazo más cercano
    Hit best{0, 0, 0};
    std::vector<Hit> hits;
    const auto hit = [&](float a, float cx, float cy) {
        if (a <= 0) return;
        hits.push_back({a, x - cx, y - cy});
        if (a > best.a) best = hits.back();
    };
    for (const Stroke& s : strokes) {
        const float in = s.thin ? 0.4f : 0;  // lo que se le quita de grosor
        const auto v = [&](float d) { return stem.at(d + stem.half * in); };
        const auto h = [&](float d) { return bar.at(d + (stem.half > bar.half * 1.5f ? 0 : bar.half * in)); };
        for (size_t i = 0; i < std::max<size_t>(s.p.size() - 1, 1); ++i) {
            const Point a = s.p[i], b = s.p[std::min(i + 1, s.p.size() - 1)];
            const float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
            const float t = l > 0 ? ((x - a.x) * dx + (y - a.y) * dy) / l : 0;
            const float cx = x - a.x - dx * std::clamp(t, 0.0f, 1.0f), cy = y - a.y - dy * std::clamp(t, 0.0f, 1.0f);
            const bool straight = std::fabs(dx) < 0.01f || std::fabs(dy) < 0.01f;
            if (straight && (t < 0 ? a.square : t > 1 ? b.square : true)) {  // con las puntas rectas
                const bool past = t < 0 || t > 1;
                const float ax = std::fabs(cx), ay = std::fabs(cy);
                if (l == 0) hit(std::min(v(ax), h(ay)), cx, cy);  // un punto
                else if (std::fabs(dx) < 0.01f) hit(past ? std::min(v(ax), bar.at(ay)) : v(ax), cx, cy);
                else hit(past ? std::min(h(ay), stem.at(ax)) : h(ay), cx, cy);
                continue;
            }
            // Inclinado o curvo: entre los dos grosores, según lo que mire a cada lado
            const float d = std::hypot(cx, cy), k = d > 0.01f ? cx * cx / (d * d) : l > 0 ? dy * dy / l : 1;
            hit(v(d) * k + h(d) * (1 - k), cx, cy);
        }
    }
    float facing = 0;
    for (const Hit& o : hits)
        if (std::hypot(o.x - best.x, o.y - best.y) > stem.half * 3) facing = std::max(facing, o.a);
    return best.a + facing * (1 - best.a / 255);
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

// Dónde empieza lo macizo yendo hacia dentro desde un borde: la opacidad pasa ahí de tres cuartos. < 0: en ningún sitio
template <class Alpha> float edge(const Alpha& alpha, int n, int peak) {
    const float level = float(peak) * 0.75f;
    for (int i = 0; i < n; ++i) {
        const float now = float(alpha(i)), before = i ? float(alpha(i - 1)) : 0;
        if (now >= level) return float(i) + 0.5f - (now - level) / std::max(now - before, 1.0f);
    }
    return -1;
}

// El trazo que hay en el borde de un corte: su centro, y su opacidad de ahí hacia fuera
template <class Alpha> bool measure(const Alpha& alpha, int n, int peak, Profile& out) {
    const float from = edge(alpha, n, peak);
    if (from < 0) return false;
    int last = int(from + 0.5f);
    while (last < n && float(alpha(last)) >= float(peak) * 0.75f) ++last;
    if (last >= n) return false;
    const float in = float(alpha(last - 1)), next = float(alpha(last));
    const float to = float(last) - 0.5f + (in - float(peak) * 0.75f) / std::max(in - next, 1.0f), centre = (from + to) / 2;
    out.half = (to - from) / 2;
    for (int k = 0; float(k) < (centre + 1) * Profile::kSteps; ++k) {
        const float x = centre - float(k) / Profile::kSteps - 0.5f;
        const int i = int(std::floor(x));
        const float a = i >= 0 ? float(alpha(i)) : 0, b = i + 1 >= 0 ? float(alpha(i + 1)) : 0;
        out.a.push_back(a + (b - a) * (x - float(i)));
    }
    return true;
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
    // Medidas: el palo izquierdo de la H, el trazo de arriba de la E y los sitios de los palos; en las minúsculas, los de la n y la z
    const FontGlyph H = f.g['H'], E = f.g['E'], n = f.g['n'], z = f.g['z'];
    const Cut cH(f, H), cE(f, E), cn(f, n), cz(f, z);
    if (!cH.ok() || !cE.ok() || H.w <= 0 || H.h <= 0) return false;
    const int peak = cH.peak();
    const float sx = float(cH.x1 - cH.x0) / H.w, sy = float(cH.y1 - cH.y0) / H.h;  // texels por punto
    const auto row = [](const Cut& c, int percent) { return c.y0 + (c.y1 - c.y0) * percent / 100; };
    const auto column = [](const Cut& c, int percent) { return c.x0 + (c.x1 - c.x0) * percent / 100; };
    const auto fromLeft = [&](const Cut& c, int y) { return [&c, y](int i) { return c.alpha(c.x0 + i, y); }; };
    const auto fromRight = [&](const Cut& c, int y) { return [&c, y](int i) { return c.alpha(c.x1 - 1 - i, y); }; };
    const auto fromTop = [&](const Cut& c, int x) { return [&c, x](int i) { return c.alpha(x, c.y0 + i); }; };
    const auto fromBase = [&](const Cut& c, int x) { return [&c, x](int i) { return c.alpha(x, c.y1 - 1 - i); }; };
    Profile stem, bar;
    if (!measure(fromLeft(cH, row(cH, 30)), cH.x1 - cH.x0, peak, stem) || !measure(fromTop(cE, column(cE, 60)), cE.y1 - cE.y0, peak, bar)) return false;
    // Los sitios de los palos de una letra y los de los trazos de arriba y abajo de otra, en texels de la primera
    auto frame = [&](const Cut& c, const FontGlyph& g, int y, const Cut& ct, const FontGlyph& gt, int x, Frame& out) {
        const float l = edge(fromLeft(c, y), c.x1 - c.x0, peak), r = edge(fromRight(c, y), c.x1 - c.x0, peak);
        const float t = edge(fromTop(ct, x), ct.y1 - ct.y0, peak), b = edge(fromBase(ct, x), ct.y1 - ct.y0, peak);
        const float down = float(c.y0) + (g.ascent - gt.ascent) * sy;
        out = {float(c.x0) + l + stem.half, float(c.x1) - r - stem.half, down + t + bar.half, down + float(ct.y1 - ct.y0) - b - bar.half};
        return l >= 0 && r >= 0 && t >= 0 && b >= 0 && out.right > out.left && out.base > out.top;
    };
    Frame upper, lower;
    if (!frame(cH, H, row(cH, 30), cE, E, column(cE, 60), upper)) return false;
    // Hay fuentes de solo mayúsculas (la de los títulos grandes)
    const bool small = n.w > 0 && z.w > 0 && cn.ok() && cz.ok() && frame(cn, n, row(cn, 70), cz, z, column(cz, 50), lower);
    const int reach = int(std::max(stem.a.size(), bar.a.size())) / Profile::kSteps + 1;
    // El resplandor, además de transparente, es más oscuro: el color va con la opacidad. Lo que no salga en la H y la E, entre los vecinos
    float tone[256] = {};
    int seen[256] = {};
    for (const Cut* c : {&cH, &cE})
        for (int y = c->y0; y < c->y1; ++y)
            for (int x = c->x0; x < c->x1; ++x) {
                const int k = c->alpha(x, y);
                tone[k] += float(c->at(x, y)[1]), ++seen[k];
            }
    for (int k = 0, last = -1; k < 256; ++k) {
        if (!seen[k]) continue;
        tone[k] /= float(seen[k]);
        for (int m = last + 1; m < k; ++m) tone[m] = last < 0 ? tone[k] : tone[last] + (tone[k] - tone[last]) * float(m - last) / float(k - last);
        last = k;
    }
    for (int m = peak + 1; m < 256; ++m) tone[m] = tone[peak];
    // Las de píxeles, sin suavizar
    bool pixels = true;
    for (int y = cH.y0; y < cH.y1; ++y)
        for (int x = cH.x0; x < cH.x1; ++x) pixels = pixels && (cH.alpha(x, y) == 0 || cH.alpha(x, y) == peak);

    for (const auto& s : kSame) f.g[s.code] = f.g[uint8_t(s.as)];

    // Las demás, en filas nuevas debajo de la textura
    const int oldH = f.h;
    int penX = 0, penY = oldH, rowH = 0;
    const bool mono = std::fabs(advance(f.g['i']) - advance(f.g['m'])) < 1;
    auto draw = [&](uint8_t code, const char* strokes, const Frame& from, const Cut& cut, const FontGlyph& like) {
        Frame fr = from;
        // Las de tres palos, más anchas. Si la fuente es de ancho fijo, solo un texel por lado y sin mover la siguiente letra
        const bool wide = std::strchr("\xC6\xD4\xD8\xD9\xDB\xDE\xE6\xEC\xF4\xF8\xF9\xFB\xFE", char(code)) != nullptr;
        const float extra = !wide ? 0 : mono ? 2 : std::round((fr.right - fr.left) * 0.4f);
        fr.right += extra;
        if (mono) fr.left -= extra / 2, fr.right -= extra / 2;
        const std::vector<Stroke> lines = trace(strokes, fr);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const Stroke& s : lines)
            for (const Point& pt : s.p) x0 = std::min(x0, pt.x), x1 = std::max(x1, pt.x), y0 = std::min(y0, pt.y), y1 = std::max(y1, pt.y);
        const int bx = int(std::floor(x0)) - reach, by = int(std::floor(y0)) - reach;
        const int w = int(std::ceil(x1)) + reach - bx, h = int(std::ceil(y1)) + reach - by;
        if (w > f.w) return;
        if (penX + w > f.w) penX = 0, penY += rowH, rowH = 0;
        if (penY + h > f.h) f.h = penY + h, f.px.resize(size_t(f.w) * size_t(f.h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                uint8_t* p = &f.px[(size_t(penY + y) * size_t(f.w) + size_t(penX + x)) * 4];
                const float a = opacity(lines, stem, bar, float(bx + x) + 0.5f, float(by + y) + 0.5f);
                p[3] = uint8_t(pixels ? (a * 2 >= float(peak) ? peak : 0) : std::lround(a));
                p[0] = p[1] = p[2] = uint8_t(std::lround(tone[p[3]]));
            }
        FontGlyph& o = f.g[code];
        // v, de momento en texels: el alto de la textura aún puede crecer
        o.u0 = float(penX) / float(f.w), o.u1 = float(penX + w) / float(f.w), o.v0 = float(penY), o.v1 = float(penY + h);
        o.w = float(w) / sx, o.h = float(h) / sy;
        o.left = like.left + float(bx - cut.x0) / sx;
        o.right = advance(like) + (mono ? 0 : extra / sx) - o.left - o.w;
        o.ascent = like.ascent + float(cut.y0 - by) / sy;
        penX += w, rowH = std::max(rowH, h);
    };
    bool fresh[256] = {};
    for (const Shape& s : kUpper) {
        draw(s.code, s.strokes, upper, cH, H), fresh[s.code] = true;
        // La minúscula es igual, a su tamaño, si no tiene forma propia
        const uint8_t low = s.code >= 0xC0 ? uint8_t(s.code + 0x20) : s.code == 0xAA ? 0xBA : 0;
        const bool own = std::any_of(std::begin(kLower), std::end(kLower), [&](const Shape& l) { return l.code == low; });
        if (small && low && !own) draw(low, s.strokes, lower, cn, n), fresh[low] = true;
    }
    if (small)
        for (const Shape& s : kLower) draw(s.code, s.strokes, lower, cn, n), fresh[s.code] = true;
    for (int i = 0; i < 256; ++i) {
        const float k = fresh[i] ? 1 / float(f.h) : float(oldH) / float(f.h);
        f.g[i].v0 *= k, f.g[i].v1 *= k;
    }
    if (!small) {  // cada minúscula, con su mayúscula
        for (int c = 0xE0; c <= 0xFF; ++c) f.g[c] = f.g[c - 0x20];
        const struct { uint8_t low, up; } kPairs[] = {{0xB8, 0xA8}, {0xBA, 0xAA}, {0xBF, 0xAF}, {0xB4, 0xA5}, {0xB3, 0xB2}, {0xA2, 0xA1}, {0xBC, 0xA3}, {0xBE, 0xBD}};
        for (const auto& p : kPairs) f.g[p.low] = f.g[p.up];
        for (int c = 'a'; c <= 'z'; ++c)
            if (f.g[c].w <= 0) f.g[c] = f.g[c - 'a' + 'A'];
    }
    return true;
}

}  // namespace f3
