// f3info ruso <carpeta Data> <salida.png>: los textos de una copia en ruso (Windows-1251).
// Dice qué página de códigos se ha reconocido en los plugins, comprueba que ningún texto acaba en '?', y pinta una muestra con las
// ocho fuentes del juego y con la nuestra de 5×7. Para probar sin una copia rusa, tools/ruso_de_mentira.py hace una a partir de la inglesa.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "data/charset.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/cell.h"
#include "world/menu_tiles.h"
#include "world/text_canvas.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

// f3info acentos <carpeta Data>: el francés, el alemán, el italiano y el español, tal como vienen en los plugins (Windows-1252): ninguna letra
// acaba en '?', ni con las fuentes del juego ni con la nuestra
int acentosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    int bad = 0;
    auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; };
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    setTextCharset(Charset::kWestern);
    std::string letters = "\x8A\x9A\x8E\x9E\x9F";  // Šš Žž Ÿ
    for (int c = 0xC0; c < 0x100; ++c) letters += char(c);
    std::string lost, moved;
    for (char c : letters) {
        const std::string u = gameTextToUtf8(std::string(1, c)), p = vrtext::plain(u);
        if (u == "?" || p.find('?') != std::string::npos || p.empty() || !vrtext::glyph(p[0])) lost += u + " ";
        if (utf8ToGameText(u) != std::string(1, c) || vrtext::plain(p) != p) moved += u + " ";
    }
    check(lost.empty(), "las " + std::to_string(letters.size()) + " letras con tilde tienen dibujo" + (lost.empty() ? "" : ", menos " + lost));
    check(moved.empty(), "ida y vuelta sin cambios" + (moved.empty() ? "" : ", menos " + moved));
    const struct { const char *text, *plain; } kLines[] = {
        {"\xC7" "a a \xE9t\xE9 tr\xE8s d\xE9licat, m\xEAme \xE0 No\xEBl : o\xF9 est le c\x9Cur ?", "Ca a ETE trEs dElicat, mEme A NoEl : oU est le cOEur ?"},
        {"\xAB Re\xE7u \xBB \x85 l\x92\xEEle", "\" ReCu \" ... l'Ile"}, {"Gr\xFC\xDF" "e, \xC4rzte", "GrUSSe, Arzte"}, {"\xBF" "Est\xE1s ah\xED, ni\xF1o?", "\xBF" "EstAs ahI, niNo?"}};
    const auto lower = [](std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; };
    for (const auto& l : kLines) {
        const std::string u = gameTextToUtf8(std::string(l.text)), p = vrtext::plain(u);
        check(lower(p) == lower(l.plain), u + " -> " + p);
    }
    const float ink[3] = {60, 255, 120};
    MenuDoc doc(gd, 1280, 720, ink, false);
    std::string all;
    for (const char* l : {"ÀÂÇÈÉÊËÎÏÔÙÛàâçèéêëîïôùû«»", "ÄÖÜäöüß", "ÌÒìò", "ÁÍÓÚÑáíóúñ¿¡"}) all += utf8ToGameText(l);
    for (int f = 1; f <= 8; ++f) {
        std::string without;
        for (char c : all) if (!(f == 8 && c == '\xDF') && !doc.hasLetters(f, std::string(1, c))) without += gameTextToUtf8(std::string(1, c));
        check(without.empty(), "fuente " + std::to_string(f) + " del juego: " + (without.empty() ? "están las del francés, el alemán, el italiano y el español" : "faltan " + without));
    }
    std::printf(bad ? "%d MAL\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

int rusoCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    int bad = 0;
    auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; };
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    std::printf("textos en %s\n", textCharset() == Charset::kCyrillic ? "cirílico (Windows-1251)" : "alfabeto latino (Windows-1252)");

    // Los textos que se leen: ninguno con letras perdidas, ni en los menús ni en los subtítulos
    size_t texts = 0, lost = 0, moved = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("INFO") && r.type != fourcc("WEAP") && r.type != fourcc("NOTE") && r.type != fourcc("QUST") && r.type != fourcc("TERM")) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type != fourcc("FULL") && s.type != fourcc("DESC") && s.type != fourcc("NAM1") && s.type != fourcc("ITXT")) continue;
            const std::string u = gameTextToUtf8(s.data, s.size), p = vrtext::plain(u);
            const auto marks = [](const std::string& t) { return std::count(t.begin(), t.end(), '?'); };
            ++texts;
            if (marks(p) != std::count(s.data, s.data + s.size, uint8_t('?'))) {
                if (++lost <= 5) std::printf("  %08X: %s\n", r.formId, u.c_str());
            }
            moved += gameTextToUtf8(utf8ToGameText(u)) != u || vrtext::plain(p) != p;
        }
    }
    std::printf("%zu textos, %zu con letras perdidas\n", texts, lost);
    check(texts > 0 && lost * 1000 <= texts, "los textos se leen");
    check(moved == 0, "ida y vuelta sin cambios");

    // Muestra
    setTextCharset(Charset::kCyrillic);
    constexpr int kW = 1280, kH = 1500;
    const float ink[3] = {60, 255, 120};
    MenuDoc doc(gd, kW, kH, ink, false);
    std::vector<uint8_t> px(size_t(kW) * kH * 4, 0);
    const char* const kLines[] = {"АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ", "абвгдеёжзийклмнопрстуфхцчшщъыьэюя", "Съешь ещё этих мягких булок, да выпей чаю. Vault 101"};
    // El trazo de las letras que se dibujan aquí, contra el de las latinas de la fuente: la luz de una fila que corta los dos palos, o la
    // de una columna que corta el trazo de arriba
    auto ink1 = [&](int f, const char* letter, bool bar) {
        std::vector<uint8_t> p(px.size(), 0);
        doc.drawText(p, f, 100, 100, utf8ToGameText(letter));
        auto lit = [&](int x, int y) { const size_t i = (size_t(y) * kW + size_t(x)) * 4; return int(p[i + 1]) * p[i + 3] / 255; };
        int x0 = kW, y0 = kH, x1 = 0, y1 = 0, sum = 0;
        for (int y = 0; y < 300; ++y)
            for (int x = 0; x < 300; ++x)
                if (lit(x, y) > 150) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        if (bar) for (int y = 0; y < y0 + (y1 - y0) * 3 / 10; ++y) sum += lit(x0 + (x1 - x0) * 6 / 10, y);
        else for (int x = 0; x < 300; ++x) sum += lit(x, y0 + (y1 - y0) * (letter[0] == 'n' || !std::strcmp(letter, "п") ? 7 : 3) / 10);
        return sum;
    };
    for (int f = 1; f <= 8; ++f) {
        const struct { const char *latin, *russian; bool bar; } kTwins[] = {{"H", "П", false}, {"n", "п", false}, {"E", "Г", true}};
        std::string what = "fuente " + std::to_string(f) + ": trazo como el de las latinas:";
        bool ok = true;
        for (const auto& t : kTwins) {
            if (f == 8 && t.latin[0] == 'n') continue;  // sin minúsculas
            const int a = ink1(f, t.latin, t.bar), b = ink1(f, t.russian, t.bar);
            const double diff = a ? 100.0 * (b - a) / a : 100;
            char one[64];
            std::snprintf(one, sizeof one, " %s/%s %+.0f %%", t.russian, t.latin, diff);
            what += one, ok = ok && std::fabs(diff) < (f == 8 ? 15 : 10);  // la 8 trae los huecos rellenos de resplandor
        }
        check(ok, what);
    }
    float y = 10;
    for (int f = 1; f <= 8; ++f) {
        if (f == 8) y += 40;  // no trae minúsculas y se pinta de la línea base hacia arriba
        std::string all;
        for (const char* l : kLines) all += utf8ToGameText(l);
        check(doc.hasLetters(f, all), "fuente " + std::to_string(f) + ": están todas las letras rusas");
        for (const char* l : kLines) {
            const std::string t = utf8ToGameText(l);
            doc.drawText(px, f, 20, y, t);
            y += doc.lineHeight(f) + 4;
        }
    }
    vrtext::Canvas c;
    c.resize(kW, kH);
    const uint8_t white[4] = {235, 235, 235, 255};
    int cy = int(y) + 10;
    for (const char* l : kLines) c.text(20, cy, l, white, 2), cy += 22;
    std::vector<uint8_t> rgb;
    for (size_t i = 0; i < px.size(); i += 4)
        for (size_t k = 0; k < 3; ++k) rgb.push_back(uint8_t(std::max(px[i + k] * px[i + 3] / 255, int(c.px[i + k]))));
    writePng(argv[3], kW, kH, rgb);
    return bad ? 1 : 0;
}
