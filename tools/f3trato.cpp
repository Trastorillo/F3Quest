// f3info trato: las listas de los contenedores y del comercio (src/world/goods_menus.cpp) con cuatro objetos inventados: filtros,
// orden, "How many?" y el trato que se cierra al final. No necesita los datos del juego
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "world/character.h"

using namespace f3;

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef, kCaps = CharacterSystem::kCaps;
constexpr uint32_t kBox = 0x900, kShop = 0x901;
enum : uint32_t { kPistol = 0x10, kVest, kStim, kBook, kScrap, kRounds, kPin, kHidden };

struct Data {
    std::vector<uint8_t> b;
    Data& raw(const char* type, const void* p, size_t n) {
        b.insert(b.end(), type, type + 4), b.push_back(uint8_t(n)), b.push_back(uint8_t(n >> 8));
        b.insert(b.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
        return *this;
    }
    Data& text(const char* type, const std::string& s) { return raw(type, s.c_str(), s.size() + 1); }
};

void item(EsmFile& esm, uint32_t type, uint32_t form, const std::string& name, int value, float weight) {
    Data d;
    d.text("EDID", "t" + std::to_string(form)).text("FULL", name);
    uint8_t v[16] = {};
    const auto put = [&](size_t at, const void* p) { std::memcpy(v + at, p, 4); };
    const int health = 100;
    if (type == fourcc("WEAP") || type == fourcc("ARMO")) put(0, &value), put(4, &health), put(8, &weight), d.raw("DATA", v, 16);
    else if (type == fourcc("AMMO")) put(8, &value), d.raw("DATA", v, 13);
    else if (type == fourcc("ALCH")) put(0, &weight), d.raw("DATA", v, 4), put(0, &value), d.raw("ENIT", v, 16);
    else if (type == fourcc("BOOK")) v[1] = 0xFF, put(2, &value), put(6, &weight), d.raw("DATA", v, 10);
    else put(0, &value), put(4, &weight), d.raw("DATA", v, 8);
    esm.addOwn(type, form, d.b);
}

}  // namespace

int tratoCommand() {
    EsmFile esm;
    item(esm, fourcc("MISC"), kCaps, "Bottle Cap", 1, 0);
    item(esm, fourcc("WEAP"), kPistol, "10mm Pistol", 200, 3);
    item(esm, fourcc("ARMO"), kVest, "Vault Suit", 60, 1);
    item(esm, fourcc("ALCH"), kStim, "Stimpak", 20, 0);
    item(esm, fourcc("BOOK"), kBook, "big Book of Science", 25, 1);
    item(esm, fourcc("MISC"), kScrap, "Scrap Metal", 1, 1);
    item(esm, fourcc("AMMO"), kRounds, "10mm Round", 1, 0);
    item(esm, fourcc("MISC"), kPin, "Coffee Mug", 1, 1);
    for (uint32_t ref : {kBox, kShop}) {
        const uint32_t base = ref + 0x100;
        esm.addOwn(fourcc("CONT"), base, Data().text("EDID", "box" + std::to_string(ref)).text("FULL", ref == kBox ? "Locker" : "Moira Brown").b);
        esm.addOwn(fourcc("REFR"), ref, Data().raw("NAME", &base, 4).b);
    }
    CharacterSystem cs(esm);
    CharacterMenus& m = cs.menus();
    using I = MenuInput;
    int bad = 0;
    const auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; };
    const auto names = [&] {
        std::string out;
        for (const MenuLine& l : m.screen().lines) out += (out.empty() ? "" : "|") + l.text;
        return out;
    };
    const auto is = [&](const std::string& want, const std::string& what) {
        const std::string now = names();
        check(now == want, what + (now == want ? "" : ": " + now + " y tocaba " + want));
    };
    const auto pick = [&](const std::string& start) {
        for (int i = 0; i < 40; ++i) m.input(I::Up);
        for (int i = 0; i < 40; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text.rfind(start, 0) == 0) return true;
            m.input(I::Down);
        }
        return check(false, "está " + start), false;
    };
    const auto mine = [&](uint32_t f) { return cs.itemCount(P, f); };
    const auto theirs = [&](uint32_t ref, uint32_t f) { return cs.itemCount(ref, f); };

    std::puts("Contenedor");
    cs.addItem(kBox, kStim, 3, true), cs.addItem(kBox, kPistol, 8, true), cs.addItem(kBox, kBook, 1, true);
    cs.addItem(kBox, kCaps, 90, true), cs.addItem(kBox, kScrap, 7, true), cs.addItem(kBox, kRounds, 200, true);
    m.openContainer(kBox);
    is("TAKE ALL|10mm Pistol (8)|10mm Round (200)|big Book of Science|Bottle Cap (90)|Scrap Metal (7)|Stimpak (3)", "por orden alfabético, sin mirar mayúsculas");
    check(m.screen().filter == "ALL" && m.screen().load.rfind("WG 0/", 0) == 0, "sin filtro, y lo que pesa lo que lleva: " + m.screen().load);
    m.input(I::NextTab), is("TAKE ALL|10mm Pistol (8)", "armas");
    m.input(I::NextTab), check(m.screen().filter == "AID", "ropa no hay: se la salta");
    is("TAKE ALL|big Book of Science|Stimpak (3)", "medicinas y libros");
    m.input(I::NextTab), is("TAKE ALL|Bottle Cap (90)|Scrap Metal (7)", "varios");
    m.input(I::NextTab), is("TAKE ALL|10mm Round (200)", "munición");
    m.input(I::NextTab), check(m.screen().filter == "ALL", "y vuelta a todo");
    m.input(I::PrevTab), check(m.screen().filter == "AMMO", "hacia atrás");
    m.pointTab(0, 1), check(m.screen().filter == "ALL" && m.screen().tab == 0, "con el puntero, el filtro");
    pick("Bottle Cap"), m.input(I::Accept), check(mine(kCaps) == 90, "las chapas se cogen todas sin preguntar");
    pick("10mm Round"), m.input(I::Accept), check(mine(kRounds) == 200, "lo que no pesa, también");
    pick("Scrap Metal"), m.input(I::Accept);
    check(names().find("How many?") != std::string::npos && mine(kScrap) == 0, "de un montón, pregunta cuántos");
    check(m.screen().lines.back().value == "< 7 OF 7 >", "empieza por todos: " + m.screen().lines.back().value);
    m.input(I::Left), m.input(I::Left), m.input(I::Accept);
    check(mine(kScrap) == 5 && theirs(kBox, kScrap) == 2 && m.container() == kBox, "cinco, y se quedan dos");
    check(m.screen().lines[size_t(m.screen().selected)].text == "Scrap Metal (2)", "y sigue elegido");
    m.input(I::Accept), check(mine(kScrap) == 6 && theirs(kBox, kScrap) == 1, "con pocos, de uno en uno");
    pick("10mm Pistol"), m.input(I::Accept), m.input(I::Back), check(mine(kPistol) == 0 && m.open(), "B no mueve nada y vuelve a la lista");
    m.input(I::Accept), m.pointPin(0.5f), m.input(I::Accept), check(mine(kPistol) == 4, "con la regla");
    m.input(I::Right);
    is("10mm Pistol (4)|10mm Round (200)|Bottle Cap (90)|Scrap Metal (6)", "lo suyo, igual");
    check(m.screen().load.rfind("WG 18/", 0) == 0, "pesa más: " + m.screen().load);
    pick("10mm Round"), m.input(I::Accept);
    m.input(I::PrevTab), check(m.screen().lines.back().value == "< 150 OF 200 >", "los gatillos, de cuarto en cuarto: " + m.screen().lines.back().value);
    m.input(I::Down), check(m.screen().lines.back().value == "< 140 OF 200 >", "abajo, la veinteava parte: " + m.screen().lines.back().value);
    for (int i = 0; i < 6; ++i) m.input(I::PrevTab);
    m.input(I::Accept), check(mine(kRounds) == 200, "con cero no pasa nada");
    pick("Scrap Metal"), m.screen();
    cs.addItem(P, kVest, 1, true), cs.addItem(P, kPin, 1, true);
    check(m.screen().lines[size_t(m.screen().selected)].text == "Scrap Metal (6)", "si llega otra cosa, lo elegido sigue elegido");
    m.input(I::Map), check(m.screen().tab == 0, "X cambia de lado");
    m.input(I::Up), m.input(I::Up), m.input(I::Up), m.input(I::Up), m.input(I::Up), m.input(I::Up), m.input(I::Accept);
    check(!theirs(kBox, kStim) && !theirs(kBox, kPistol) && !theirs(kBox, kBook), "TAKE ALL se lo lleva todo");
    is("(EMPTY)", "y queda vacío");
    m.input(I::Back), check(!m.open(), "B lo cierra");

    std::puts("Comercio");
    cs.removeItem(P, kCaps, 1000, true), cs.removeItem(P, kRounds, 1000, true), cs.removeItem(P, kPin, 9, true);
    cs.addItem(P, kCaps, 100, true), cs.addItem(P, kRounds, 11, true);
    cs.addItem(kShop, kCaps, 50, true), cs.addItem(kShop, kStim, 9, true), cs.addItem(kShop, kBook, 1, true);
    const double stim = cs.price(kStim, 1, true), book = cs.price(kBook, 1, true), gun = cs.price(kPistol, 1, false), round = cs.price(kRounds, 1, false);
    std::printf("     Stimpak %.1f, libro %.1f, pistola %.1f, bala %.1f\n", stim, book, gun, round);
    check(round > 0 && round < 1, "una bala vale menos de una chapa");
    m.openBarter(kShop);
    is("big Book of Science|Stimpak (9)", "sin las chapas, que no se venden");
    m.input(I::Alt), check(mine(kCaps) == 100, "sin trato no hay nada que aceptar");
    pick("Stimpak"), m.input(I::Accept), m.input(I::Left), m.input(I::Left), m.input(I::Left), m.input(I::Left), m.input(I::Left), m.input(I::Left), m.input(I::Left), m.input(I::Accept);
    is("big Book of Science|Stimpak (7)", "dos al trato");
    check(mine(kStim) == 3 && mine(kCaps) == 100 && theirs(kShop, kStim) == 9, "pero aún no han cambiado de manos");
    std::printf("     %s\n     %s\n", m.screen().status.c_str(), m.screen().footer.c_str());
    check(m.screen().status == "YOU 100  PAY " + std::to_string(int(2 * stim)) + "  THEM 50", "lo que se paga");
    m.input(I::Right);
    is("10mm Pistol (8)|10mm Round (11)|big Book of Science|Scrap Metal (7)|Stimpak (3)|+ Stimpak (2)|Vault Suit", "en su lado, lo que viene");
    pick("+ Stimpak"), check(m.screen().footer.rfind("A: RETURN", 0) == 0, "que se puede devolver");
    m.input(I::Accept), is("10mm Pistol (8)|10mm Round (11)|big Book of Science|Scrap Metal (7)|Stimpak (3)|+ Stimpak|Vault Suit", "se devuelve uno");
    pick("10mm Round"), m.input(I::Accept), m.input(I::Left), m.input(I::Accept);
    const int net = cs.dealTotal(kShop, {{kStim, 1}}, {{kRounds, 10}});
    check(net == int(std::floor(stim - 10 * round)), "diez balas cuentan con sus décimas: " + std::to_string(net));
    m.input(I::Back), is("Exit without trading?|NO|YES", "al salir con un trato a medias, pregunta");
    m.input(I::Accept), check(m.kind() == CharacterMenus::kBarter && m.screen().lines.size() > 3, "y se puede seguir");
    m.input(I::Alt);
    check(mine(kStim) == 4 && mine(kRounds) == 1 && theirs(kShop, kRounds) == 10 && mine(kCaps) == 100 - net && theirs(kShop, kCaps) == 50 + net, "Y lo cierra todo de una vez, por la diferencia");
    check(m.screen().status.find("PAY") == std::string::npos && m.open(), "y se puede hacer otro");
    // Ella no tiene para tanto, pero con lo que se le compra, sí
    for (int i = 0; i < 9; ++i) cs.addItem(kShop, kVest, 1, true);
    pick("10mm Pistol"), m.input(I::Accept), m.pointPin(0.25f);
    const int guns = m.screen().lines.back().value == "< 2 OF 8 >" ? 2 : 0;
    m.input(I::Accept), cs.takeNotices(), m.input(I::Alt);
    const auto poor = cs.takeNotices();
    check(guns == 2 && mine(kPistol) == 8 && poor.size() == 1, "si no le llega, no: " + (poor.empty() ? "" : poor[0]));
    m.input(I::Left), pick("Vault Suit"), m.input(I::Accept), m.pointPin(2.0f / 9), m.input(I::Accept);
    const int back = -cs.dealTotal(kShop, {{kVest, 2}}, {{kPistol, 2}}), before = mine(kCaps);
    check(back > 0 && m.screen().status.find("  GET " + std::to_string(back) + "  ") != std::string::npos, "con dos trajes a cambio, le da " + std::to_string(back));
    m.input(I::Alt), check(mine(kPistol) == 6 && mine(kVest) == 3 && mine(kCaps) == before + back, "y eso sí puede");
    // Sin chapas
    cs.removeItem(P, kCaps, 10000, true), cs.takeNotices();
    pick("Stimpak"), m.input(I::Accept), m.input(I::Accept), m.input(I::Alt);
    const auto broke = cs.takeNotices();
    check(broke.size() == 1 && mine(kStim) == 4, "sin chapas no se compra: " + (broke.empty() ? "" : broke[0]));
    // Lo del trato se acaba mientras tanto
    cs.removeItem(kShop, kStim, 100, true);
    check(names().find("Stimpak") == std::string::npos && m.screen().status.find("PAY") == std::string::npos, "si ya no lo tiene, sale del trato");
    m.input(I::Back), check(!m.open(), "sin trato, B sale sin preguntar");
    std::printf("%d fallos\n", bad);
    return bad ? 1 : 0;
}
