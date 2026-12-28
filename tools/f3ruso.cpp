// f3info ruso <carpeta Data> <salida.png>: los textos de una copia en ruso (Windows-1251).
// Dice qué página de códigos se ha reconocido en los plugins, comprueba que ningún texto acaba en '?', y pinta una muestra con las
// ocho fuentes del juego y con la nuestra de 5×7. Para probar sin una copia rusa, tools/ruso_de_mentira.py hace una a partir de la inglesa.
#include <algorithm>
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
    float y = 10;
    for (int f = 1; f <= 8; ++f)
        for (const char* l : kLines) {
            const std::string t = utf8ToGameText(l);
            check(doc.textWidth(f, t) > 0, "fuente " + std::to_string(f));
            doc.drawText(px, f, 20, y, t);
            y += doc.lineHeight(f) + 4;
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
