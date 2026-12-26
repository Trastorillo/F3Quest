// f3info guardado <esm> <carpeta de pruebas> <partida anterior>...: el paso de las partidas a un formato nuevo.
//   - cargarla, guardarla y volverla a cargar en un mundo recién hecho: mismo inventario, misiones, sitio y estado, y
//     las mismas secciones byte a byte (menos lo que se haya añadido al final)
//   - SaveStore: la copia que se deja antes de pisarla (a mano y en los guardados automáticos), que es idéntica, que hay
//     una sola, que no sale en la lista y que, si no se puede hacer, la partida no se toca
//   - partidas cortadas o dañadas
//   - una partida con DLC abierta sin ellos: no se cierra
// f3info guardado foto <carpeta nueva>: el nombre y la foto de la lista de partidas, y borrar una
// La carpeta de pruebas se crea aparte dentro de la que se diga; las partidas de entrada solo se leen.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/character.h"
#include "world/facegen.h"
#include "world/game_world.h"
#include "world/savegame.h"

using namespace f3;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {
constexpr uint32_t P = CharacterSystem::kPlayerRef;
int bad = 0;
bool check(const std::string& what, bool ok, const std::string& extra = "") {
    std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
    bad += !ok;
    return ok;
}
// Con el motivo, si ha fallado
bool tried(const std::string& what, bool ok, std::string& err) {
    check(what, ok, ok ? "" : err);
    err.clear();
    return ok;
}
Bytes slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void spit(const std::string& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
uint32_t versionOf(const Bytes& b) {
    uint32_t v = 0;
    if (b.size() >= 8) std::memcpy(&v, &b[4], 4);
    return v;
}

struct Game : GameView {
    CharacterSystem cs;
    GameWorld w;
    Game(const EsmFile& esm, const QuestDb& db) : cs(esm), w(esm, db, *this) {
        std::string err;
        cs.load(&err);
        FaceState::get().reset();
        cs.attachQuests(&db, &w.objectivesShown(), &w.objectivesDone());
        GameHooks h;
        h.actors = &cs;
        h.character = &cs;
        w.setHooks(h);
    }
    void run(float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            w.tick(0.1f);
            cs.tick(0.1f);
            if (w.menuOpen() && !w.hookMenuOpen()) w.pressButton(0);
        }
    }
};

// Lo que el jugador notaría, en texto
struct State {
    std::string items, quests, place, body;
    size_t itemCount = 0, questCount = 0;
};
State stateOf(Game& g, const QuestDb& db) {
    State s;
    char b[160];
    for (const InvEntry& e : g.cs.playerInventory().items()) {
        std::snprintf(b, sizeof b, "%08X %d %d %.4f;", e.form, e.count, int(e.equipped), g.cs.playerInventory().condition(e.form));
        s.items += b, ++s.itemCount;
    }
    std::map<uint32_t, const Quest*> all;
    for (const auto& [id, q] : db.quests) all[id] = &q;
    for (const auto& [id, q] : all) {
        const QuestRuntime& rt = g.w.quests();
        std::snprintf(b, sizeof b, "%08X %d %d %d", id, rt.getStage(id), int(rt.running(id)), int(rt.completed(id)));
        s.quests += b;
        s.questCount += rt.running(id);
        for (const QuestStage& st : q->stages) s.quests += rt.stageDone(id, uint16_t(st.index)) ? "1" : "0";
        s.quests += ";";
    }
    for (const auto& k : g.w.objectivesShown()) s.quests += std::to_string(k.first) + "/" + std::to_string(k.second) + (g.w.objectivesDone().count(k) ? "x;" : ";");
    float at[3] = {0, 0, 0};
    g.w.refPos(P, at);
    std::snprintf(b, sizeof b, "celda %08X (%.2f, %.2f, %.2f)", g.w.refCell(P), at[0], at[1], at[2]);
    s.place = b;
    std::snprintf(b, sizeof b, "nivel %d, hora %.3f", g.cs.level(P), g.w.hour());
    s.body = b;
    for (int a = 0; a < 77; ++a) std::snprintf(b, sizeof b, " %.3f", g.cs.getAV(P, a)), s.body += b;
    for (uint32_t n : g.cs.noteList()) std::snprintf(b, sizeof b, " %08X", n), s.body += b;
    return s;
}
void same(const State& a, const State& b) {
    check("  inventario", a.items == b.items, std::to_string(a.itemCount) + " objetos");
    check("  misiones, etapas y objetivos", a.quests == b.quests, std::to_string(a.questCount) + " en marcha");
    check("  posición", a.place == b.place, b.place);
    check("  estado (valores, nivel, hora y notas)", a.body == b.body, b.body.substr(0, b.body.find(' ', 24)));
}

// Las secciones viejas tienen que seguir ahí byte a byte; al final puede haber algo más
void sections(const Bytes& a, const Bytes& b) {
    std::vector<SaveSection> sa, sb;
    std::string diff;
    bool ok = unpackSave(a, sa) && unpackSave(b, sb) && sa.size() == sb.size();
    for (size_t i = 0; ok && i < sa.size(); ++i) {
        const std::string tag = fourccStr(sa[i].tag);
        if (tag == "HEAD") continue;  // lleva la fecha
        const size_t n = std::min(sa[i].size, sb[i].size);
        size_t at = 0;
        while (at < n && sa[i].data[at] == sb[i].data[at]) ++at;
        diff += (diff.empty() ? "" : ", ") + tag + " " + std::to_string(sa[i].size);
        if (sa[i].size != sb[i].size) diff += "->" + std::to_string(sb[i].size);
        if (at < n) diff += " (cambia en " + std::to_string(at) + ")";
    }
    std::printf("     secciones: %s\n", ok ? diff.c_str() : "no coinciden");
}
}  // namespace

// El nombre y la foto que enseña la lista, y borrar una. No necesita los datos del juego
int photo(const std::string& dir) {
    std::error_code ec;
    if (fs::exists(dir, ec)) return std::fprintf(stderr, "ya existe %s: hace falta una carpeta nueva\n", dir.c_str()), 1;
    SaveHeader h;
    h.place = "Megaton", h.level = 4, h.when = 1766500000;
    SaveWriter head, name, other;
    io(head, h);
    std::string who = "Albert";
    io(name, who);
    std::vector<uint32_t> rest{1, 2, 3};
    io(other, rest);
    const Bytes old = packSave({{fourcc("HEAD"), head.out}, {fourcc("WRLD"), other.out}});
    const Bytes named = packSave({{fourcc("HEAD"), head.out}, {fourcc("NAME"), name.out}, {fourcc("WRLD"), other.out}});
    Image im;
    im.width = kSavePictureW, im.height = kSavePictureH;
    for (int i = 0; i < im.width * im.height; ++i)
        for (int c : {i % 256, i / 256, i * 7 % 256, 255}) im.rgba.push_back(uint8_t(c));
    const Bytes full = addSavePicture(named, im);
    std::vector<SaveSection> a, b;
    bool same = unpackSave(named, a) && unpackSave(full, b) && b.size() == a.size() + 1;
    for (size_t i = 0; same && i < a.size(); ++i) same = a[i].tag == b[i].tag && a[i].size == b[i].size && !std::memcmp(a[i].data, b[i].data, a[i].size);
    check("con la foto, lo demás queda igual", same, std::to_string(full.size() - named.size()) + " bytes más");
    Image back;
    bool close = readSavePicture(full, back) && back.width == im.width && back.height == im.height && back.rgba.size() == im.rgba.size();
    for (size_t i = 0; close && i < im.rgba.size(); ++i) close = std::abs(int(back.rgba[i]) - int(im.rgba[i])) <= 8;
    check("la foto vuelve entera", close);
    unpackSave(addSavePicture(full, im), b);
    check("ponerla dos veces no la repite", b.size() == a.size() + 1);
    check("una foto vacía no cambia la partida", addSavePicture(named, Image{}) == named);
    const SaveStore st(dir);
    st.write("partida1", old), st.write("partida2", full);
    std::string first, second;
    for (const auto& e : st.list()) (e.name == "partida1" ? first : second) = e.player + "/" + e.header.place;
    check("la lista: con nombre, y sin él las de antes", first == "/Megaton" && second == "Albert/Megaton", first + " " + second);
    check("la de antes no tiene foto; la nueva, sí", !st.picture("partida1") && st.picture("partida2"));
    check("se borra solo la elegida", st.remove("partida2") && st.list().size() == 1 && st.list()[0].name == "partida1");
    std::printf(bad ? "HAY FALLOS: %d mal\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

int guardadoCommand(int argc, char** argv) {
    if (argc == 4 && std::string(argv[2]) == "foto") return photo(argv[3]);
    if (argc < 5) return 2;
    std::string err;
    EsmFile esm, base;
    QuestDb db, dbBase;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !base.load(argv[2], &err) || !dbBase.load(base, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    for (int i = 4; i < argc; ++i) {
        const Bytes old = slurp(argv[i]);
        std::printf("== %s: %zu bytes, formato %u\n", argv[i], old.size(), versionOf(old));
        if (!check("es de un formato anterior", versionOf(old) && versionOf(old) < kSaveVersion)) continue;
        const std::string dir = std::string(argv[3]) + "/guardado_" + std::to_string(i - 3);
        std::error_code ec;
        if (fs::exists(dir, ec)) {
            std::fprintf(stderr, "ya existe %s: hace falta una carpeta vacía\n", dir.c_str());
            return 1;
        }
        fs::create_directories(dir, ec);
        const SaveStore st(dir);
        auto file = [&](const std::string& n) { return dir + "/" + n; };

        Bytes now;
        State before;
        {
            Game g(esm, db);
            if (!tried("se abre", g.w.loadGame(old, &err), err)) continue;
            before = stateOf(g, db);
            g.w.bodySlots[1] = 0x434F, g.w.bodySlots[2] = 0x4353;
            now = g.w.saveGame();
        }
        check("se guarda en el formato nuevo", versionOf(now) == kSaveVersion, std::to_string(now.size()) + " bytes");
        sections(old, now);
        {
            // La sección tal cual, leída otra vez: lo mismo que se acaba de escribir
            Game g(esm, db);
            tried("se vuelve a abrir", g.w.loadGame(now, &err), err);
            same(before, stateOf(g, db));
            check("las armas de la cadera y la espalda siguen en su sitio", !g.w.bodySlots[0] && g.w.bodySlots[1] == 0x434F && g.w.bodySlots[2] == 0x4353 && !g.w.bodySlots[3]);
            const Bytes again = g.w.saveGame();
            std::vector<SaveSection> a, b;
            unpackSave(now, a), unpackSave(again, b);
            bool eq = a.size() == b.size();
            for (size_t k = 1; eq && k < a.size(); ++k) eq = a[k].size == b[k].size && !std::memcmp(a[k].data, b[k].data, a[k].size);
            check("y guardarla otra vez da los mismos bytes", eq);
            g.w.cellReady(true);
            g.run(20);
            check("sigue 20 s de juego", true);
        }

        std::printf("-- la copia\n");
        spit(file("partida1.f3q"), old);
        tried("se pisa la partida vieja", st.write("partida1", now, &err), err);
        std::vector<std::string> c = st.oldCopies();
        check("queda una copia idéntica byte a byte", c.size() == 1 && slurp(file(c[0])) == old, c.empty() ? "" : c[0]);
        check("y la nueva entera", slurp(file("partida1.f3q")) == now);
        for (int k = 0; k < 5; ++k) st.write("partida1", now);
        check("no se repite al guardar más veces", st.oldCopies().size() == 1);
        check("en la lista de cargar solo está la partida", st.list().size() == 1 && st.list()[0].name == "partida1");
        check("una partida nueva no deja copia", st.write("partida2", now) && st.oldCopies().size() == 1);
        fs::copy_file(file(c[0]), file("vuelta.f3q"), ec);
        Bytes back;
        {
            Game g(esm, db);
            check("la copia, con su nombre de antes, se abre", st.read("vuelta", back) && back == old && g.w.loadGame(back, &err));
        }
        fs::remove(file("vuelta.f3q"), ec);

        std::printf("-- guardados automáticos\n");
        Bytes olds[3];
        for (int k = 0; k < 3; ++k) {  // tres viejas distintas: cambia la fecha de la cabecera, que va con su CRC
            olds[k] = old;
            olds[k][24] ^= uint8_t(k + 1);
            uint32_t crc = 0xFFFFFFFFu;
            for (size_t j = 12; j < olds[k].size(); ++j) {
                crc ^= olds[k][j];
                for (int q = 0; q < 8; ++q) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
            }
            crc = ~crc;
            std::memcpy(&olds[k][8], &crc, 4);
            spit(file("auto" + std::to_string(k + 1) + ".f3q"), olds[k]);
        }
        bool all = true;
        for (int k = 0; k < 8; ++k) all = st.writeAuto(now, &err) && all;
        tried("ocho seguidos", all, err);
        c = st.oldCopies();
        int found = 0;
        for (const Bytes& o : olds)
            for (const std::string& n : c) found += slurp(file(n)) == o;
        check("las tres viejas tienen su copia, y no hay más", found == 3 && c.size() == 4, std::to_string(c.size()) + " copias con la de antes");
        check("quedan tres automáticas y las dos a mano", st.list().size() == 5);

        std::printf("-- si la copia falla\n");
        spit(file("partida3.f3q"), old);
        // Una carpeta con el nombre del fichero que hay que crear: no se puede escribir
        std::string first;
        for (const std::string& n : st.oldCopies())
            if (n.rfind("partida1", 0) == 0) first = "partida3" + n.substr(8);
        fs::create_directories(file(first + ".tmp"), ec);
        err.clear();
        check("no se guarda", !st.write("partida3", now, &err), err);
        check("la partida vieja sigue intacta", slurp(file("partida3.f3q")) == old);
        fs::remove(file(first + ".tmp"), ec);
        check("al arreglarse, se guarda con su copia", st.write("partida3", now, &err) && slurp(file(first)) == old);
        spit(file("auto3.f3q"), old);
        const Bytes a1 = slurp(file("auto1.f3q"));
        const std::string autoCopy = "auto3" + first.substr(8);
        fs::create_directories(file(autoCopy + ".tmp"), ec);
        err.clear();
        check("la automática tampoco se guarda", !st.writeAuto(now, &err), err);
        check("y no se corre ninguna", slurp(file("auto3.f3q")) == old && slurp(file("auto1.f3q")) == a1 && !fs::exists(file("autonueva.f3q"), ec));
        fs::remove(file(autoCopy + ".tmp"), ec);

        std::printf("-- cortadas y dañadas\n");
        fs::create_directories(file("partida1.f3q.tmp"), ec);  // no deja escribir la nueva
        check("si no se puede escribir, la de antes sigue entera", !st.write("partida1", old, &err) && slurp(file("partida1.f3q")) == now);
        fs::remove(file("partida1.f3q.tmp"), ec);
        spit(file("partida1.f3q.tmp"), Bytes(now.begin(), now.begin() + long(now.size() / 2)));  // se apagó a medias
        check("un corte a medias no toca la partida ni sale en la lista", slurp(file("partida1.f3q")) == now && st.write("partida1", now) &&
                                                                              !fs::exists(file("partida1.f3q.tmp"), ec));
        {
            Game g(esm, db);
            g.w.loadGame(now, &err);
            const State was = stateOf(g, db);
            int accepted = 0, tried = 0;
            for (const Bytes* src : {static_cast<const Bytes*>(&old), static_cast<const Bytes*>(&now)})
                for (size_t n = 0; n < src->size(); n += 1 + src->size() / 97) {
                    Bytes cut(src->begin(), src->begin() + long(n)), flip = *src;
                    flip[n] ^= 0x40;
                    accepted += g.w.loadGame(cut, &err);
                    if (n < 4 || n >= 8) accepted += g.w.loadGame(flip, &err);
                    tried += 2;
                }
            check("ninguna se da por buena", accepted == 0, std::to_string(tried) + " probadas");
            const State is = stateOf(g, db);
            check("y la partida en marcha no cambia", was.items == is.items && was.quests == is.quests && was.place == is.place);
            const size_t listed = st.list().size();
            spit(file("partida9.f3q"), Bytes(now.begin(), now.end() - 10));
            check("no salen en la lista", st.list().size() == listed);
        }

        std::printf("-- con los DLC quitados de la carpeta\n");
        {
            Game g(base, dbBase);
            tried("se abre", g.w.loadGame(old, &err), err);
            g.w.cellReady(true);
            g.run(20);
            const Bytes kept = g.w.saveGame();
            check("sigue 20 s sin cerrarse", true);
            Game h(esm, db);
            tried("con los DLC de vuelta se abre", h.w.loadGame(kept, &err), err);
            size_t was = 0, is = 0;
            Game o(esm, db);
            o.w.loadGame(old, &err);
            for (const auto& [id, q] : db.quests)
                if (id >> 24) was += o.w.quests().running(id), is += h.w.quests().running(id);
            check("y siguen sus misiones", was == is, std::to_string(is) + " en marcha");
        }
    }
    std::printf(bad ? "HAY FALLOS: %d mal\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}
