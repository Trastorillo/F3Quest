// Órdenes de f3info para misiones, diálogos y guiones (el principio del juego, ver INICIO.md):
//   f3info quests <esm> [filtro]              misiones: EditorID, nombre, etapas, objetivos
//   f3info quest <esm> <EditorID> [fuente]    etapas, objetivos y guiones de resultado desensamblados
//   f3info script <esm> <EditorID|formID> [fuente]  un SCPT desensamblado
//   f3info dialog <esm> <misión> [max]        temas e INFO de una misión
//   f3info opderive <esm>                     deduce opcode -> nombre comparando bytecode y texto
//   f3info opcount <esm> <misión...> [--celdas prefijo]  inventario de funciones usadas
//   f3info scriptcheck <esm>                  desensambla todo y cuenta lo que no entiende
//   f3info usos <esm> <EditorID>              guiones y registros que lo nombran; celda si es una referencia
//   f3info etapa <esm> <misión> <n>           ejecuta en seco una etapa: lo que haría en el mundo
//   f3info partida <esm> [segundos] [paso] [--mujer] [--hasta CG02]  partida nueva desde CG00 con el mundo (game_world)
//       --pasar-frases: pulsa A en cada frase de una conversación con el jugador
//       --guardar <s> <fichero>: guarda la partida en ese segundo; --cargar <fichero>: empieza desde ella
//       --mision MQ01,MQ02: al salir del Refugio, el piloto sigue esas misiones (tools/f3piloto); --saltar: fuerza la
//       etapa siguiente donde se atasca; --atasco <s>: cuánto espera. --inicio <misión> <etapa>: la pone al empezar.
//       --guardar-cada <s>: cada s segundos guarda, carga en la misma partida y comprueba que sale lo mismo
//       --quieto: no desplazarse ni resolver combates automáticamente. --derrotar <EDID> <segundo>: simula una baja.
//       --ir-a <EDID>: comienza junto a una referencia del mismo exterior.
//       --boton <texto>: el piloto elige el botón que lo contenga (para probar una decisión; se puede repetir)
//       --foto <s> <png>: con --escena, lo que ve el jugador en ese segundo y a cuántos grados de él mira cada uno
//       --retratos <s> <base>: con --escena, la cabeza de cada personaje cercano vista desde los ojos del jugador y de cerca,
//       con el pelo como antes (_antes) y como ahora (_ahora)
//       --celda <EDID>: la partida nueva empieza en esa celda, sin la historia (con --hora <h> y --quieto)
//       --fotos-asiento <base>: con --escena, por cada tipo de mueble, el primero que lo usa entrando, sentado y saliendo
//       El jugador anda como en las gafas: el cuerpo no gira (en las gafas solo lo gira el stick) y la cabeza mira aparte, a
//       --cabeza <grados> del cuerpo al llegar a un sitio (110); se para donde le pilla, no en el centro, y no está nunca quieto del
//       todo, tampoco sentado. --exacto: como antes, al centro de cada sitio y girando el cuerpo entero
//       --mirar <EDID>: el jugador gira la cabeza hacia él, sin girar el cuerpo (en las gafas son dos giros)
//       --recorrido <s> x,y [x,y,z...]: desde ese segundo el jugador va por esos puntos (sin choques), pase lo que pase; con --quieto.
//       Sigue el suelo; con z, a esa altura de golpe (otro piso)
//       --respuesta <n>: en los menús de diálogo elige siempre la opción n (o la última)
//       --max-repes <n>: falla si alguien dice la misma frase más de n veces (con --quieto, los diálogos que se atascan)
//       --escena: con la celda montada y el combate del motor, como en las gafas; al final, quién se desliza al andar
//       --jugador <pasos>: con --escena y sin piloto, un jugador con los mandos y los choques de las gafas (f3jugador.h)
//   f3info refs <esm> <celda> [filtro]        referencias de una celda: base, posición, caja de disparo (XPRM)
//   f3info pack <esm> <filtro>               paquetes de IA cuyo EditorID contiene el filtro: tipo, sitio, objetivo
//   f3info info <esm> <formID hex>            una INFO: misión, tema, condiciones
//   f3info condiciones <esm> <Función,...>   diálogos, paquetes y misiones cuyas condiciones la usan, con lo que piden
//   f3info vmcheck <esm>                      ejecuta todos los guiones en seco y cuenta los errores
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "data/esm.h"
#include "data/game_files.h"
#include "script/bytecode.h"
#include "script/opcodes.h"
#include "script/quest_runtime.h"
#include "script/script_data.h"
#include "audio/decode.h"
#include "audio/soundscape.h"
#include "data/bsa.h"
#include "world/combat.h"
#include "world/collision.h"
#include "world/cell.h"
#include "world/destruction.h"
#include "world/door_anim.h"
#include "world/actor.h"
#include "world/actor.h"
#include "world/character.h"
#include "world/char_menus.h"
#include "world/face_editor.h"
#include "world/facegen.h"
#include "world/game_world.h"
#include <memory>
#include "world/quest.h"
#include "world/idle.h"
#include "world/head_look.h"
#include "preview.h"
#include "f3piloto.h"
#include "f3jugador.h"

using namespace f3;

bool openGameArchives(const f3::EsmFile& esm, const std::string& dir, f3::GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

ScriptNames makeNames(const EsmFile& esm) {
    ScriptNames n;
    n.function = [](uint16_t op) -> std::string {
        const char* s = opcodeName(op);
        return s ? s : "";
    };
    n.form = [&esm](uint32_t id) -> std::string {
        const Record* r = esm.byFormId(id);
        return r ? esm.editorId(*r) : "";
    };
    return n;
}

std::string formName(const EsmFile& esm, uint32_t id) {
    if (!id) return "-";
    const Record* r = esm.byFormId(id);
    std::string e = r ? esm.editorId(*r) : "";
    char b[16];
    std::snprintf(b, sizeof b, "%08X", id);
    return e.empty() ? std::string(b) : e;
}

std::string funcLabel(uint16_t op) {
    const char* s = opcodeName(op);
    char b[24];
    std::snprintf(b, sizeof b, "Func%04X", op);
    return s ? s : b;
}

std::string condText(const EsmFile& esm, const QuestDb& db, const Condition& c) {
    std::string s;
    static const char* runOn[] = {"", "objetivo.", "", "combate.", "enlazada."};
    if (c.runOn == 2) s += formName(esm, c.reference) + ".";
    else if (c.runOn < 5) s += runOn[c.runOn];
    s += funcLabel(uint16_t(c.function + 0x1000));
    // Los parámetros pueden ser formID o números: se muestran como formID si existen
    for (uint32_t p : {c.param1, c.param2}) {
        if (!p) continue;
        // Etapas, índices de variable, sexo...: números pequeños, aunque coincidan con un formID del juego
        // (por debajo de 0x800 solo el jugador, 0x14 y 0x7, son referencias que salen en condiciones)
        if (esm.byFormId(p) && (p >= 0x800 || p == 0x14 || p == 0x7)) s += " " + formName(esm, p);
        else s += " " + std::to_string(p);
    }
    s += std::string(" ") + conditionOpText(c.op) + " ";
    if (c.flags & 4) {
        auto g = db.globals.find(c.global);
        s += g != db.globals.end() ? g->second.edid : formName(esm, c.global);
    } else {
        char b[32];
        std::snprintf(b, sizeof b, "%g", c.value);
        s += b;
    }
    if (c.flags & 1) s += " OR";
    return s;
}

void printScript(const EsmFile& esm, const ScriptCode& sc, const std::string& indent, bool source) {
    std::string txt = disassemble(sc, makeNames(esm));
    size_t a = 0;
    while (a < txt.size()) {
        size_t b = txt.find('\n', a);
        if (b == std::string::npos) b = txt.size();
        std::printf("%s%s\n", indent.c_str(), txt.substr(a, b - a).c_str());
        a = b + 1;
    }
    if (source && !sc.source.empty()) {
        std::printf("%s--- texto (SCTX) ---\n", indent.c_str());
        std::string s = sc.source;
        s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
        size_t p = 0;
        while (p < s.size()) {
            size_t q = s.find('\n', p);
            if (q == std::string::npos) q = s.size();
            std::printf("%s| %s\n", indent.c_str(), s.substr(p, q - p).c_str());
            p = q + 1;
        }
    }
}

// Todos los guiones del ESM: SCPT y los incrustados en QUST/INFO
void forEachScript(const EsmFile& esm, const QuestDb& db, const std::function<void(const ScriptCode&, const std::string&)>& fn) {
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("SCPT")) continue;
        ScriptCode sc;
        if (loadScript(esm, r, sc)) fn(sc, sc.edid);
    }
    for (const auto& [id, q] : db.quests)
        for (const QuestStage& st : q.stages)
            for (const QuestLogEntry& e : st.entries)
                if (!e.script.empty()) fn(e.script, q.edid + " etapa " + std::to_string(st.index));
    for (const auto& [id, info] : db.infos) {
        char b[32];
        std::snprintf(b, sizeof b, "INFO %08X", id);
        if (!info.beginScript.empty()) fn(info.beginScript, b);
        if (!info.endScript.empty()) fn(info.endScript, std::string(b) + " fin");
    }
}

// ---- Deducción de la tabla de opcodes a partir del texto de los guiones ----

std::string stripComment(const std::string& l) {
    std::string s;
    bool inStr = false;
    for (char c : l) {
        if (c == '"') inStr = !inStr;
        if (c == ';' && !inStr) break;
        s += c;
    }
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> identifiers(const std::string& l) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < l.size()) {
        if (l[i] == '"') {  // cadenas: fuera
            size_t j = l.find('"', i + 1);
            i = j == std::string::npos ? l.size() : j + 1;
            continue;
        }
        if (std::isalpha(uint8_t(l[i])) || l[i] == '_') {
            size_t j = i;
            while (j < l.size() && (std::isalnum(uint8_t(l[j])) || l[j] == '_')) ++j;
            out.push_back(l.substr(i, j - i));
            i = j;
        } else if (std::isdigit(uint8_t(l[i]))) {
            while (i < l.size() && (std::isalnum(uint8_t(l[i])) || l[i] == '.' || l[i] == '_')) ++i;
        } else {
            ++i;
        }
    }
    return out;
}

bool isDecl(const std::string& first) {
    static const std::set<std::string> d = {"short", "long", "float", "int", "ref", "reference"};
    return d.count(lower(first)) != 0;
}

struct Votes {
    std::map<std::string, int> byLower;          // nombre en minúsculas -> votos
    std::map<std::string, std::map<std::string, int>> spelling;  // minúsculas -> forma escrita -> veces
};

int opderive(const EsmFile& esm, const QuestDb& db) {
    std::map<uint16_t, Votes> votes;
    std::map<uint16_t, int> blockVotesTotal;
    std::map<uint16_t, std::map<std::string, int>> blockVotes;
    int scripts = 0, aligned = 0;
    static const std::set<std::string> keywords = {"if", "elseif", "else", "endif", "set", "to", "begin", "end",
                                                   "return", "scn", "scriptname", "player", "playerref"};
    forEachScript(esm, db, [&](const ScriptCode& sc, const std::string&) {
        if (sc.source.empty()) return;
        ++scripts;
        std::vector<Statement> st;
        if (!parseStatements(sc.code, st)) return;
        // Líneas de código del texto
        std::vector<std::string> lines;
        std::string src = sc.source;
        size_t p = 0;
        while (p <= src.size()) {
            size_t q = src.find('\n', p);
            if (q == std::string::npos) q = src.size();
            std::string l = stripComment(src.substr(p, q - p));
            p = q + 1;
            if (l.empty()) continue;
            auto ids = identifiers(l);
            if (!ids.empty() && isDecl(ids[0])) continue;
            lines.push_back(l);
        }
        if (lines.size() != st.size()) return;
        ++aligned;
        // Nombres que no pueden ser funciones: variables locales y EditorID de las referencias
        std::set<std::string> notFunc;
        for (const ScriptVar& v : sc.vars) notFunc.insert(lower(v.name));
        for (const ScriptRef& r : sc.refs)
            if (!r.isLocal) {
                const Record* rr = esm.byFormId(r.id);
                if (rr) notFunc.insert(lower(esm.editorId(*rr)));
            }
        for (size_t k = 0; k < st.size(); ++k) {
            const Statement& s = st[k];
            auto ids = identifiers(lines[k]);
            if (s.op == kOpBegin && s.len >= 2 && ids.size() >= 2) {
                uint16_t bt = rd16(s.data);
                blockVotes[bt][ids[1]]++;
                blockVotesTotal[bt]++;
                continue;
            }
            std::vector<uint16_t> calls;
            if (s.op >= kOpFunctionBase) {
                calls.push_back(s.op);
                // ref.Funcion: el nombre es el identificador tras el punto
                std::string l = lines[k];
                size_t sp = l.find_first_of(" \t,");
                std::string head = l.substr(0, sp);
                size_t dot = head.find('.');
                std::string name = dot != std::string::npos ? head.substr(dot + 1) : head;
                auto& v = votes[s.op];
                v.byLower[lower(name)] += 4;  // el primer identificador de la sentencia es casi seguro el nombre
                v.spelling[lower(name)][name]++;
                continue;
            }
            // Llamadas dentro de expresiones: se reparten entre los identificadores candidatos
            std::vector<Statement> one = {s};
            std::vector<uint8_t> tmp;
            tmp.resize(4 + s.len);
            tmp[0] = uint8_t(s.op), tmp[1] = uint8_t(s.op >> 8), tmp[2] = uint8_t(s.len), tmp[3] = uint8_t(s.len >> 8);
            if (s.len) std::memcpy(&tmp[4], s.data, s.len);
            forEachCall(tmp, [&](const CallSite& c) { calls.push_back(c.op); });
            if (calls.empty()) continue;
            std::vector<std::string> cand;
            for (const std::string& id : ids)
                if (!keywords.count(lower(id)) && !notFunc.count(lower(id))) cand.push_back(id);
            if (cand.size() == calls.size()) {
                for (size_t c = 0; c < calls.size(); ++c) {
                    votes[calls[c]].byLower[lower(cand[c])] += 2;
                    votes[calls[c]].spelling[lower(cand[c])][cand[c]]++;
                }
            } else {
                for (uint16_t op : calls)
                    for (const std::string& id : cand) {
                        votes[op].byLower[lower(id)] += 1;
                        votes[op].spelling[lower(id)][id]++;
                    }
            }
        }
    });
    std::fprintf(stderr, "%d guiones con texto, %d alineados línea a línea\n", scripts, aligned);
    for (auto& [op, v] : votes) {
        // Ganador: el más votado. Se avisa si el segundo está cerca.
        std::vector<std::pair<int, std::string>> s;
        for (auto& [n, c] : v.byLower) s.push_back({c, n});
        std::sort(s.rbegin(), s.rend());
        // Abreviaturas (evp, imod, cios...): si el segundo es más largo y empieza igual o le gana en
        // letras, se toma el largo como nombre y la abreviatura queda en el comentario.
        size_t win = 0;
        if (s.size() > 1 && s[0].second.size() <= 5 && s[1].second.size() > s[0].second.size() + 2 &&
            s[1].first * 8 >= s[0].first && s[1].second[0] == s[0].second[0])
            win = 1;
        auto spell = [&](const std::string& low) {
            // La forma escrita más frecuente que empiece por mayúscula y tenga otra mayúscula dentro
            std::string best, any;
            int bc = -1, ac = -1;
            for (auto& [w, c] : v.spelling[low]) {
                int up = 0;
                for (char ch : w) up += (ch >= 'A' && ch <= 'Z');
                if (std::isupper(uint8_t(w[0])) && up >= 2 && c > bc) bc = c, best = w;
                if (c > ac) ac = c, any = w;
            }
            if (best.empty()) { best = any; best[0] = char(std::toupper(uint8_t(best[0]))); }
            return best;
        };
        std::printf("    {0x%04X, \"%s\"},", op, spell(s[win].second).c_str());
        if (win) std::printf("  // también %s", spell(s[0].second).c_str());
        else if (s.size() > 1 && s[1].first * 4 >= s[0].first) std::printf("  // DUDA: %d frente a %s %d", s[0].first, s[1].second.c_str(), s[1].first);
        std::printf("\n");
    }
    for (auto& [bt, m] : blockVotes) {
        std::string best;
        int bc = -1;
        for (auto& [n, c] : m)
            if (c > bc) bc = c, best = n;
        std::printf("// bloque %u = %s (%d/%d)\n", bt, best.c_str(), bc, blockVotesTotal[bt]);
    }
    return 0;
}

// ---- Inventario de funciones ----

struct FuncInventory {
    std::map<uint16_t, int> calls;       // opcode -> veces en guiones
    std::map<uint16_t, int> conditions;  // opcode -> veces en condiciones
    std::map<uint16_t, int> blocks;      // tipo de bloque -> veces
    int scripts = 0, failed = 0, bytes = 0;
    std::set<const void*> seen;

    void add(const ScriptCode& sc) {
        if (sc.empty() || seen.count(&sc)) return;
        seen.insert(&sc);
        ++scripts;
        bytes += int(sc.code.size());
        if (!forEachCall(sc.code, [&](const CallSite& c) { calls[c.op]++; })) ++failed;
        std::vector<Statement> st;
        if (parseStatements(sc.code, st))
            for (const Statement& s : st)
                if (s.op == kOpBegin && s.len >= 2) blocks[rd16(s.data)]++;
    }
    void add(const std::vector<Condition>& cs) {
        for (const Condition& c : cs) conditions[uint16_t(c.function + 0x1000)]++;
    }
};

uint32_t scriptOfBase(const EsmFile& esm, uint32_t base) {
    const Record* r = esm.byFormId(base);
    if (!r) return 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return 0;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("SCRI") && s.size >= 4) return rd32(s.data);
    return 0;
}

}  // namespace

namespace {

// Mundo de mentira: escribe cada llamada y cuenta las funciones. Devuelve 0 salvo lo que haría atascarse
// (GetButtonPressed: -1, ningún botón).
class PrintWorld : public WorldHost {
public:
    PrintWorld(const EsmFile& esm, bool quiet) : esm_(esm), quiet_(quiet) {}
    double call(const ScriptCall& c) override {
        std::string f = funcLabel(c.op);
        ++counts[f];
        if (f == "GetButtonPressed") return -1;
        if (quiet_ || f.rfind("Get", 0) == 0 || f.rfind("Is", 0) == 0 || f.rfind("Has", 0) == 0) return 0;  // consultas: no se escriben
        std::string line = "    ";
        if (c.explicitTarget) line += formName(esm_, c.target) + ".";
        line += f;
        for (const ScriptArg& a : c.args) {
            line += " ";
            if (a.kind == ScriptArg::kForm) line += formName(esm_, a.form);
            else if (a.kind == ScriptArg::kString) line += "\"" + a.str + "\"";
            else {
                char b[32];
                std::snprintf(b, sizeof b, "%g", a.num);
                line += b;
            }
        }
        if (line == last_) { ++repeat_; return 0; }
        flush();
        std::printf("%s\n", line.c_str());
        last_ = line;
        return 0;
    }
    void flush() {
        if (repeat_) std::printf("    (x%d)\n", repeat_ + 1);
        repeat_ = 0;
        last_.clear();
    }
    std::map<std::string, int> counts;

private:
    const EsmFile& esm_;
    bool quiet_;
    std::string last_;
    int repeat_ = 0;
};

// Vista de consola de "f3info partida": escribe lo que pasa con la hora de la simulación y busca cada voz en
// Fallout - Voices.bsa (si está junto al ESM) para dar a la frase su duración de verdad.
// --escena: la celda del jugador montada de verdad y el combate del motor enchufado, como en las gafas. Mide a cada
// personaje que se desplaza: si sus pies no se mueven respecto al cuerpo, se desliza.
class PartidaStage {
public:
    PartidaStage(const EsmFile& esm, const GameData& data) : combat(esm, data), esm_(esm), data_(data) {}
    CombatWorld combat;
    const CellScene* scene() const { return scene_.get(); }
    CollisionWorld* collision() { return cw_.get(); }

    int placementOf(uint32_t ref) const {
        for (size_t i = 0; scene_ && i < scene_->placements.size(); ++i)
            if (scene_->placements[i].refId == ref) return int(i);
        return -1;
    }
    // Como app.game.onMoveRef (android/main.cpp)
    void moveRef(uint32_t ref, const float pos[3], const float* rot) {
        const int pi = placementOf(ref);
        if (pi < 0) { moveExtra(ref, pos, rot); return; }
        Placement& p = scene_->placements[size_t(pi)];
        float to[3] = {pos[0], pos[1], pos[2]};
        if (p.actor) {
            const float ground = actorFloor(pos, inFurniture(ref), 40, 300, floor());
            const float moved = std::hypot(pos[0] - p.m[12], pos[1] - p.m[13]);
            if (ground <= pos[2] || (moved > 0.5f && moved < 64.0f)) to[2] = ground;
        }
        const float none[3] = {0, 0, 0};
        movePlacement(p, to, rot ? rot : none);
        cw_->setActors(*scene_);
    }
    // Los que no son de la celda (llegan de otra o los pone la partida), como ExtraRefs (android/extra_refs.cpp): cada uno
    // en su escena, y el combate los lleva
    struct Extra { CellScene scene; CollisionWorld cw; };
    std::vector<std::unique_ptr<Extra>> extras_;
    bool inFurniture(uint32_t ref) const { return world && world->sitting(ref); }
    std::function<bool(float, float, float, float, float&)> floor() const {
        return [this](float x, float y, float top, float bottom, float& z) { return cw_ && cw_->groundHeight(x, y, top, bottom, z, false); };
    }
    Placement* extra(uint32_t ref) {
        for (auto& e : extras_)
            for (Placement& p : e->scene.placements)
                if (p.refId == ref) return &p;
        return nullptr;
    }
    void moveExtra(uint32_t ref, const float pos[3], const float* rot) {
        if (!world || !world->isActor(ref)) { outside_.insert(ref); return; }
        if (!extra(ref)) { wanted_.insert(ref); return; }
        const float none[3] = {0, 0, 0}, to[3] = {pos[0], pos[1], actorFloor(pos, inFurniture(ref), 60, 400, floor())};
        movePlacement(*extra(ref), to, rot ? rot : none);
    }
    // Cada paso: los pedidos que están aquí, a escena; los que se han ido, fuera
    void updateExtras(float dt) {
        if (!scene_ || !world) return;
        anim_.update(*scene_, dt, cw_.get());
        for (uint32_t ref : wanted_) {
            RefPlace at;
            at.ref = ref, at.base = world->refBase(ref);
            if (!at.base || extra(ref) || placementOf(ref) >= 0 || !world->enabled(ref) || !world->sameSpaceAsPlayer(ref) || !world->refPos(ref, at.pos)) continue;
            world->refRot(ref, at.rot);
            auto e = std::make_unique<Extra>();
            e->scene.lights = scene_->lights;
            addPlaced(esm_, data_, {at}, e->scene);
            if (e->scene.placements.empty()) continue;
            e->cw.build(e->scene);
            extras_.push_back(std::move(e));
            moveExtra(ref, at.pos, at.rot);
            combat.addArea(&extras_.back()->scene, &extras_.back()->cw);
        }
        wanted_.clear();
        for (auto& e : extras_)
            for (size_t i = 0; i < e->scene.placements.size(); ++i) {
                const Placement& p = e->scene.placements[i];
                const bool on = world->enabled(p.refId) && world->sameSpaceAsPlayer(p.refId);
                if (p.disabled == on) showObject(e->scene, e->cw, int(i), on);
            }
    }
    void dropExtras() {
        for (auto& e : extras_) combat.removeArea(&e->scene);
        extras_.clear();
        wanted_.clear();
    }
    std::set<uint32_t> wanted_;
    // La postura de quien lleva un segundo sentado: la cadera respecto al asiento y los pies respecto al suelo del
    // mueble, de lo que se pinta. Por postura (silla, banqueta, sofá...)
    std::map<uint32_t, std::string> poseOf;
    struct Posture { int n = 0, bad = 0; float hip[2] = {1e9f, -1e9f}, feet[2] = {1e9f, -1e9f}; };
    std::map<std::string, Posture> postures_;
    std::map<uint32_t, float> seatedFor_;
    void posture(float t, float dt, uint32_t ref, const Placement& p, const NifModel& skel, const std::vector<NifXform>& w) {
        float& since = seatedFor_[ref];
        const std::string& kf = poseOf[ref];
        if (!world->seatOf(ref) || world->seatStep(ref) != 3 || kf.empty()) { since = 0; return; }
        if ((since += dt) < 1 || since - dt >= 1) return;
        const int hip = skel.findNode("Bip01 Pelvis"), foot[2] = {skel.findNode("Bip01 L Foot"), skel.findNode("Bip01 R Foot")};
        float at[3], base[3], top;
        if (hip < 0 || foot[0] < 0 || foot[1] < 0 || !world->refPos(ref, at)) return;
        std::memcpy(base, at, sizeof(base));
        cw_->groundHeight(at[0], at[1], at[2] + 12, at[2] - 60, base[2]);
        auto on = [&](int bone, int c) { return p.m[c] * w[size_t(bone)].t[0] + p.m[4 + c] * w[size_t(bone)].t[1] + p.m[8 + c] * w[size_t(bone)].t[2] + p.m[12 + c]; };
        const float h = on(hip, 2), f = std::min(on(foot[0], 2), on(foot[1], 2)) - base[2];
        const bool surface = cw_->groundHeight(on(hip, 0), on(hip, 1), base[2] + 70, base[2] + 8, top);
        Posture& q = postures_[kf];
        ++q.n;
        const float over = surface ? h - top : 0;
        q.hip[0] = std::min(q.hip[0], over), q.hip[1] = std::max(q.hip[1], over);
        q.feet[0] = std::min(q.feet[0], f), q.feet[1] = std::max(q.feet[1], f);
        // Lo que se pinta, a la altura que dice la partida; la cadera, junto al asiento
        const bool bad = std::fabs(p.m[14] - at[2]) > 3 || (surface && (over > 25 || over < -20));
        q.bad += bad;
        std::printf("[%6.2f]   %s%s en %s con %s: cadera a %.0f del asiento%s, pies a %.0f del suelo%s\n", t, bad ? "MAL " : "",
                    formName(esm_, ref).c_str(), formName(esm_, world->baseOf(world->seatOf(ref))).c_str(), kf.c_str(), over,
                    surface ? "" : " (sin colisión)", f, extra(ref) ? " (de otra celda)" : "");
    }
    // Nadie de pie encima de un mueble, ni en el hueco de un asiento: lo que se pinta, esté haciendo lo que esté haciendo
    std::map<uint32_t, float> perched_;
    std::map<uint32_t, std::array<float, 4>> hips_;
    std::map<std::string, int> perches_;
    void perch(float t, float dt, uint32_t ref, const Placement& p, const NifModel& skel, const std::vector<NifXform>& w) {
        const int hip = skel.findNode("Bip01 Pelvis"), foot[2] = {skel.findNode("Bip01 L Foot"), skel.findNode("Bip01 R Foot")};
        if (hip < 0 || foot[0] < 0 || foot[1] < 0) return;
        auto on = [&](int bone, int c) { return p.m[c] * w[size_t(bone)].t[0] + p.m[4 + c] * w[size_t(bone)].t[1] + p.m[8 + c] * w[size_t(bone)].t[2] + p.m[12 + c]; };
        float floor, seat;
        const float x = on(hip, 0), y = on(hip, 1), h = on(hip, 2), f = std::min(on(foot[0], 2), on(foot[1], 2));
        const float scale = std::hypot(p.m[0], p.m[1], p.m[2]);
        // El asiento bajo la cadera, y la cadera a la altura de quien está de pie (sentado queda a unos 15 de él)
        const bool over = cw_->groundHeight(x, y, h, p.m[14] - 60, floor, false) && cw_->groundHeight(x, y, h, p.m[14] - 60, seat) && seat > floor + 15;
        const bool up = over && h - f > 48 * scale;
        // Al sentarse y levantarse, el cuerpo no da saltos (se le veía un instante de pie en la silla)
        const bool seat_now = world && world->seatOf(ref);
        std::array<float, 4>& was = hips_[ref];
        const float jump = std::hypot(x - was[0], y - was[1], h - was[2]);
        if (seat_now && was[3] > 0 && jump > 300 * dt + 8) {
            ++perches_[formName(esm_, ref)];
            std::printf("[%6.2f]   MAL %s: salta %.0f (%.0f de alto) en %s, paso %d\n", t, formName(esm_, ref).c_str(), jump, h - was[2],
                        formName(esm_, world->baseOf(world->seatOf(ref))).c_str(), world->seatStep(ref));
        }
        was = {x, y, h, seat_now ? 1.0f : 0.0f};
        float& since = perched_[ref];
        if (!up) { since = 0; return; }
        if ((since += dt) < 0.5f || since - dt >= 0.5f) return;
        ++perches_[formName(esm_, ref)];
        std::printf("[%6.2f]   MAL %s: de pie donde hay un mueble (pies a %.0f del suelo, mueble a %.0f, asiento suyo %s paso %d)%s\n", t, formName(esm_, ref).c_str(),
                    f - floor, seat - floor, world && world->seatOf(ref) ? formName(esm_, world->seatOf(ref)).c_str() : "-", world ? world->seatStep(ref) : 0,
                    extra(ref) ? " (de otra celda)" : "");
    }
    // Quien se sienta o se apoya en un mueble: a cuánto tiene la pared por delante y por detrás (a la altura del
    // pecho). El que se apoya en la pared ha de tenerla detrás.
    void wall(uint32_t ref, const float pos[3], float yaw) {
        if (!cw_) {  // aún sin celda montada (al cargar una partida): cuando la haya
            pendingWalls_.push_back({ref, {pos[0], pos[1], pos[2], yaw}});
            return;
        }
        const float o[3] = {pos[0], pos[1], pos[2] + 90};
        float d[2] = {-1, -1};
        for (int k = 0; k < 2; ++k) {
            const float sg = k ? -1.0f : 1.0f, dir[3] = {sg * std::sin(yaw), sg * std::cos(yaw), 0};
            CollisionWorld::RayHit h;
            if (cw_->raycast(o, dir, 300, h)) d[k] = h.t;
        }
        char line[200];
        std::snprintf(line, sizeof line, "  sentado %-24s en (%.0f %.0f %.0f) pared delante %4.0f, detrás %4.0f", formName(esm_, ref).c_str(),
                      pos[0], pos[1], pos[2], d[0], d[1]);
        seats_.insert(line);
    }
    void enableRef(uint32_t ref, bool on) {
        const int pi = placementOf(ref);
        if (pi >= 0) showObject(*scene_, *cw_, pi, on);
        else if (on) wanted_.insert(ref);
    }
    // PlayGroup: una pared que revienta, un suelo que se hunde. Como app.game.onPlayGroup
    DoorAnimator anim_;
    float playGroup(uint32_t ref, int group, float since) {
        const int pi = placementOf(ref);
        return pi < 0 ? -1.0f : anim_.playGroup(*scene_, pi, group, since, cw_.get());
    }
    // La celda en la que está el jugador; true si está lista
    bool enter(uint32_t cell) {
        if (cell == cell_) return scene_ != nullptr;
        dropExtras();
        anim_ = {};
        combat.setScene(nullptr, nullptr);
        scene_.reset();
        cw_.reset();
        cell_ = cell;
        images_.clear();
        last_.clear();
        const Record* r = esm_.byFormId(cell);
        auto sc = std::make_unique<CellScene>();
        std::string err;
        if (!r || !buildCell(esm_, data_, esm_.editorId(*r), *sc, &err)) return false;
        scene_ = std::move(sc);
        for (Placement& p : scene_->placements)
            if (p.refId && world && world->isActor(p.refId)) p.hidden = p.disabled = !world->enabled(p.refId);
        cw_ = std::make_unique<CollisionWorld>();
        cw_->build(*scene_);
        combat.setScene(scene_.get(), cw_.get());
        auto later = std::move(pendingWalls_);
        pendingWalls_.clear();
        for (const auto& [r, w] : later) wall(r, w.data(), w[3]);
        return true;
    }
    void measure(float t, float dt, IdlePlayer& idles) {
        if (!scene_) return;
        combat.setAnimTime(t);
        for (const Combatant& c : combat.combatants()) {
            const Placement& p = c.scene->placements[size_t(c.placement)];
            if (p.hidden || c.creature) continue;
            const ActorRig& rig = c.scene->rigs[size_t(c.scene->modelRig[size_t(p.model)])];
            std::vector<NifXform> pose;
            const bool own = combat.actorPose(c.scene, c.placement, pose);
            // Sentado, su postura es la del asiento: si la sigue poniendo el combate, se le ve de pie encima de la silla
            float& standing = standing_[c.ref];
            standing = own && world && world->seatStep(c.ref) ? standing + dt : 0;
            if (standing > 0.6f && standing - dt <= 0.6f) {
                ++standingSeats_;
                std::printf("[%6.2f]   MAL %s: de pie en el asiento\n", t, c.edid.c_str());
            }
            if (!own) {
                rigWorld(rig, t + p.animPhase, pose);
                idles.pose(c.ref, rig, t, p.animPhase, pose);
            }
            if (world) posture(t, dt, c.ref, p, *rig.skeleton, pose);
            perch(t, dt, c.ref, p, *rig.skeleton, pose);
            const int l = rig.skeleton->findNode("Bip01 L Foot"), r = rig.skeleton->findNode("Bip01 R Foot");
            if (l < 0 || r < 0) continue;
            Last now;
            now.x = p.m[12], now.y = p.m[13];
            // Los pies de lo que se pinta: vértices de la ropa y el cuerpo pegados a cada pie, con su paleta de huesos
            float sum[2][3] = {{0, 0, 0}, {0, 0, 0}};
            int cnt[2] = {0, 0};
            const NifModel& m = scene_->models[size_t(p.model)];
            for (const NifShape& sh : m.shapes) {
                if (!sh.skinned) continue;
                // Lo mismo que pide makeGpuShape (android/main.cpp) para mover la forma con los huesos
                if (sh.skin.bones.empty() || sh.skin.bones.size() > 64 || sh.rawPositions.size() != sh.positions.size() ||
                    sh.skin.vBone.size() != sh.positions.size() / 3 * 4)
                    rigid_[c.edid + " " + sh.name + " (" + std::to_string(sh.skin.bones.size()) + " huesos, " +
                           std::to_string(sh.rawPositions.size()) + "/" + std::to_string(sh.positions.size()) + ")"]++;
                std::vector<NifXform> pal;
                skinPalette(sh.skin, pose, pal);
                for (size_t v = 0; v * 3 + 2 < sh.positions.size() && v * 4 + 3 < sh.skin.vBone.size(); v += 5) {
                    const size_t b = sh.skin.vBone[v * 4];
                    if (b >= sh.skin.node.size() || sh.skin.vWeight[v * 4] < 0.6f) continue;
                    const int side = sh.skin.node[b] == l ? 0 : sh.skin.node[b] == r ? 1 : -1;
                    if (side < 0) continue;
                    float q[3];
                    pal[b].apply(&sh.positions[v * 3], q);
                    for (int k = 0; k < 3; ++k) sum[side][k] += q[k];
                    ++cnt[side];
                }
            }
            for (int k = 0; k < 3; ++k)
                now.feet[k] = cnt[0] && cnt[1] ? sum[0][k] / float(cnt[0]) - sum[1][k] / float(cnt[1])
                                               : pose[size_t(l)].t[k] - pose[size_t(r)].t[k];
            now.skin = cnt[0] && cnt[1];
            auto it = last_.find(c.ref);
            if (it != last_.end()) {
                const float d = std::hypot(now.x - it->second.x, now.y - it->second.y);
                if (d > 10 * dt && d < 64) {
                    float f = 0;
                    for (int k = 0; k < 3; ++k) f += std::fabs(now.feet[k] - it->second.feet[k]);
                    Tally& y = tally_[c.edid];
                    ++y.steps;
                    y.path += d, y.feet += f, y.skin += now.skin;
                    if (f < 5 * dt) {
                        if (!y.still++) y.first = t;
                        ++y.why[(own ? "clip " + std::to_string(c.anim.clip) : std::string("reposo")) + (c.walk > 1 ? " avisado" : " sin avisar")];
                    }
                }
            }
            last_[c.ref] = now;
        }
    }
    // Convivencia: cuánto rato pasa cada pareja metida una en la otra (de pie, a menos de medio cuerpo), y cuánto anda cada
    // uno por encima de algo que no es el suelo (lo que se pinta, muy por encima de por donde le lleva la malla)
    struct Shared { float still = 0, passing = 0, first = 0; float at[3] = {}; };
    struct OnTop { float time = 0, first = 0, most = 0; std::string what; float at[3] = {}; };
    std::map<std::pair<std::string, std::string>, Shared> shared_;
    std::map<std::string, OnTop> onTop_;
    std::map<uint32_t, std::array<float, 2>> crowdLast_;
    float crowdTime_ = 0;
    void crowd(float t, float dt) {
        if (!scene_ || !world) return;
        struct Body { uint32_t ref; const Placement* p; bool moving; };
        std::vector<Body> all;
        for (const Combatant& c : combat.combatants()) {
            const Placement& p = c.scene->placements[size_t(c.placement)];
            if (p.hidden || c.off || c.creature || c.state == Combatant::kDead || c.state == Combatant::kDown || world->sitting(c.ref) || world->isUnconscious(c.ref)) continue;
            auto& was = crowdLast_[c.ref];
            const float went = std::hypot(p.m[12] - was[0], p.m[13] - was[1]);
            was = {p.m[12], p.m[13]};
            all.push_back({c.ref, &p, went > 10 * dt && went < 64});
            float at[3];
            if (!world->refPos(c.ref, at) || went >= 64 || !world->sameSpaceAsPlayer(c.ref)) continue;
            const float over = p.m[14] - at[2];
            if (over < 13) continue;
            OnTop& o = onTop_[c.edid];
            if (!o.time) {
                o.first = t, std::memcpy(o.at, p.m + 12, sizeof o.at);
                CollisionWorld::RayHit h;
                const float from[3] = {p.m[12], p.m[13], p.m[14] + 8}, down[3] = {0, 0, -1};
                if (cw_->raycast(from, down, 30, h) && h.placement >= 0) {
                    const Placement& s = scene_->placements[size_t(h.placement)];
                    o.what = formName(esm_, world->refBase(s.refId));
                }
            }
            o.time += dt, o.most = std::max(o.most, over);
        }
        crowdTime_ += dt;
        for (size_t i = 0; i < all.size(); ++i)
            for (size_t k = i + 1; k < all.size(); ++k) {
                const float *a = all[i].p->m + 12, *b = all[k].p->m + 12;
                if (std::hypot(a[0] - b[0], a[1] - b[1]) > 24 || std::fabs(a[2] - b[2]) > 60) continue;
                Shared& s = shared_[std::minmax(formName(esm_, all[i].ref), formName(esm_, all[k].ref))];
                if (s.still + s.passing == 0) s.first = t, std::memcpy(s.at, a, sizeof s.at);
                (all[i].moving || all[k].moving ? s.passing : s.still) += dt;
            }
    }
    void reportCrowd() const {
        float still = 0, passing = 0, top = 0;
        for (const auto& [who, s] : shared_) {
            still += s.still, passing += s.passing;
            if (s.still + s.passing > 0.5f)
                std::printf("  solapados %s y %s: %.1f s quietos, %.1f s andando (desde %.0f, en %.0f %.0f %.0f)\n", who.first.c_str(), who.second.c_str(), s.still, s.passing, s.first, s.at[0], s.at[1], s.at[2]);
        }
        for (const auto& [who, o] : onTop_) {
            top += o.time;
            std::printf("  subido %s a %s: %.1f s, hasta %.0f (desde %.0f, en %.0f %.0f %.0f)\n", who.c_str(), o.what.c_str(), o.time, o.most, o.first, o.at[0], o.at[1], o.at[2]);
        }
        std::printf("convivencia en %.0f s: solapados %.1f s quietos y %.1f s andando (%zu parejas); subidos a algo %.1f s (%zu)\n", crowdTime_, still, passing, shared_.size(), top, onTop_.size());
    }
    // Las cabezas que siguen a alguien (Look), como en las gafas
    void turnHeads(float t, IdlePlayer& idles, const float eye[3]) {
        for (size_t i = 0; scene_ && i < scene_->placements.size(); ++i) {
            const Placement& p = scene_->placements[i];
            std::vector<NifXform> w;
            if (p.actor && !p.hidden && world->isActor(p.refId)) posed(*scene_, i, t, idles, eye, w);
        }
    }
    // --foto: lo que ve el jugador, con cada personaje en su postura, y a cuántos grados de sus ojos mira cada uno
    bool photo(float t, IdlePlayer& idles, const float eye[3], float heading, const std::string& png, bool portraits = false) {
        if (!scene_) return false;
        struct Head { std::string who; float at[3]; };
        std::vector<Head> heads;
        CellScene sc = *scene_;
        std::vector<RefPlace> more;
        for (auto& e : extras_)
            for (const Placement& p : e->scene.placements)
                if (!p.hidden) more.emplace_back(), more.back().ref = p.refId, more.back().base = world->refBase(p.refId);
        if (!more.empty()) addPlaced(esm_, data_, more, sc);
        const size_t n = sc.placements.size();
        std::vector<std::pair<int, std::vector<NifXform>>> poses;  // para lo que se mueve solo en las criaturas
        struct Held { int like; std::string model; float m[16]; };
        std::vector<Held> held;  // lo que tienen en la mano por el gesto que hacen
        for (size_t i = 0; i < n; ++i) {
            Placement& p = sc.placements[i];
            std::vector<NifXform> w, pal;
            if (const Placement* e = i >= scene_->placements.size() ? extra(p.refId) : nullptr) std::memcpy(p.m, e->m, sizeof(p.m));
            if (!p.actor || p.hidden || !posed(sc, i, t, idles, eye, w)) continue;
            const int ri = sc.modelRig[size_t(p.model)];
            const NifModel& skel = *sc.rigs[size_t(ri)].skeleton;
            std::vector<IdleObject> objects;
            idles.objects(p.refId, skel, t, w, objects);
            for (const IdleObject& o : objects) {
                Held& h = held.emplace_back();
                h.like = int(i), h.model = o.model;
                std::printf("[%6.2f]   %s tiene en la mano %s\n", t, formName(esm_, p.refId).c_str(), o.model.c_str());
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 3; ++r) {
                        h.m[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
                        h.m[c * 4 + r] = c == 3 ? p.m[12 + r] : 0;
                        for (int k = 0; k < 3; ++k) h.m[c * 4 + r] += p.m[k * 4 + r] * (c == 3 ? o.at.t[k] : o.at.s * o.at.r[k * 3 + c]);
                    }
            }
            const int head = skel.findNode("Bip01 Head"), chest = skel.findNode("Bip01 Spine2");
            if (portraits && head >= 0 && std::hypot(p.m[12] - eye[0], p.m[13] - eye[1], p.m[14] - eye[2]) < 700) {
                Head h{formName(esm_, p.refId), {0, 0, 0}};
                const float* b = w[size_t(head)].t;  // la nuca: el centro de la cabeza queda algo más arriba
                for (int c = 0; c < 3; ++c) h.at[c] = p.m[c] * b[0] + p.m[4 + c] * b[1] + p.m[8 + c] * b[2] + p.m[12 + c] + (c == 2 ? 4.0f : 0.0f);
                heads.push_back(h);
            }
            if (head >= 0 && chest >= 0 && std::hypot(p.m[12] - eye[0], p.m[13] - eye[1]) < 800) {
                float off[2];
                const int bones[2] = {head, chest};
                for (int k = 0; k < 2; ++k) {
                    const NifXform& b = w[size_t(bones[k])];
                    float f[3], y[3] = {0, 1, 0}, dot = 0, lf = 0, ld = 0;
                    b.applyDir(y, f);
                    for (int c = 0; c < 3; ++c) {
                        const float at = p.m[c] * b.t[0] + p.m[4 + c] * b.t[1] + p.m[8 + c] * b.t[2] + p.m[12 + c];
                        const float fw = p.m[c] * f[0] + p.m[4 + c] * f[1] + p.m[8 + c] * f[2], d = eye[c] - at;
                        dot += fw * d, lf += fw * fw, ld += d * d;
                    }
                    off[k] = std::acos(std::clamp(dot / std::sqrt(lf * ld), -1.0f, 1.0f)) * 57.2958f;
                }
                std::printf("[%6.2f]   mirada de %-26s cabeza a %3.0f°, pecho a %3.0f° del jugador%s\n", t,
                            formName(esm_, p.refId).c_str(), off[0], off[1], world->lookingAt(p.refId) ? " (Look)" : "");
            }
            NifModel m = sc.models[size_t(p.model)];
            for (NifShape& sh : m.shapes) {
                if (!sh.skinned) continue;
                skinPalette(sh.skin, w, pal);
                for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < sh.skin.vBone.size(); ++v) {
                    float o[3] = {0, 0, 0}, on[3] = {0, 0, 0}, q[3];
                    for (size_t k = 0; k < 4; ++k) {
                        const float g = sh.skin.vWeight[v * 4 + k];
                        const size_t b = sh.skin.vBone[v * 4 + k];
                        if (g <= 0 || b >= pal.size()) continue;
                        pal[b].apply(&sh.rawPositions[v * 3], q);
                        for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                        if (sh.rawNormals.size() != sh.rawPositions.size()) continue;
                        pal[b].applyDir(&sh.rawNormals[v * 3], q);
                        for (int c = 0; c < 3; ++c) on[c] += g * q[c];
                    }
                    for (size_t c = 0; c < 3; ++c) {
                        sh.positions[v * 3 + c] = o[c];
                        if (sh.normals.size() == sh.positions.size()) sh.normals[v * 3 + c] = on[c];
                    }
                }
            }
            sc.modelRig.push_back(ri);
            sc.shapeTexture.push_back(std::vector<int>(sc.shapeTexture[size_t(p.model)]));
            p.model = int(sc.models.size());
            sc.models.push_back(std::move(m));
            poses.emplace_back(int(i), std::move(w));
        }
        for (const Held& h : held) {
            NifModel m;
            std::string key = BsaArchive::normalize(h.model);
            if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
            if (!loadHeldModel(data_, key, m)) { std::printf("[%6.2f]   MAL no se lee %s\n", t, h.model.c_str()); continue; }
            std::vector<int> tex;
            for (const NifShape& s : m.shapes) {
                std::string f = BsaArchive::normalize(s.diffuse);
                if (!f.empty() && f.rfind("textures\\", 0) != 0) f = "textures\\" + f;
                const auto at = std::find(sc.textures.begin(), sc.textures.end(), f);
                tex.push_back(f.empty() ? -1 : int(at - sc.textures.begin()));
                if (!f.empty() && at == sc.textures.end()) sc.textures.push_back(f);
            }
            Placement p = sc.placements[size_t(h.like)];
            p.actor = false, p.looks = 0, p.model = int(sc.models.size());
            std::memcpy(p.m, h.m, sizeof(p.m)), std::memcpy(p.center, &h.m[12], sizeof(p.center));
            p.radius = 60;
            sc.models.push_back(std::move(m)), sc.shapeTexture.push_back(tex), sc.modelRig.push_back(-1);
            sc.placements.push_back(p);
        }
        if (images_.size() != sc.textures.size()) {
            images_.assign(sc.textures.size(), Image());
            std::vector<uint8_t> buf;
            for (size_t i = 0; i < sc.textures.size(); ++i)
                if (data_.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), images_[i], portraits ? 512 : 256);
        }
        PreviewCamera cam;
        std::memcpy(cam.pos, eye, sizeof(cam.pos));
        cam.heading = heading;
        cam.fovDeg = 100;
        cam.exposure = 1.6f;
        auto effects = [&](SceneFx& fx, FxFrame& frame) {
            for (const auto& [i, w] : poses) fx.setBones(sc, i, w);
            simulateFx(sc, cam, 6, &esm_, 12, fx, frame);
        };
        for (const Head& h : heads)
            for (int near = 0; near < 2; ++near) {
                float d[3], l = 0;
                for (int k = 0; k < 3; ++k) d[k] = h.at[k] - eye[k], l += d[k] * d[k];
                l = std::sqrt(l) + 1e-3f;
                const float from = near ? std::min(l, 45.0f) : l;
                for (int k = 0; k < 3; ++k) cam.pos[k] = h.at[k] - d[k] / l * from;
                cam.heading = std::atan2(d[0], d[1]), cam.pitch = std::asin(d[2] / l);
                cam.fovDeg = 2 * std::atan(17.0f / from) * 57.2958f;
                SceneFx fx;
                FxFrame frame;
                effects(fx, frame);
                const PreviewFx pfx{&fx, &frame};
                setPreviewFx(&pfx);
                for (int now = 0; now < 2; ++now) {
                    setPreviewOldHair(!now);
                    const std::string f = png + "_" + h.who.substr(0, h.who.find(' ')) + (near ? "_cerca" : "_ojos") + (now ? "_ahora" : "_antes") + ".png";
                    renderPreview(sc, images_, cam, 480, 480, f);
                    std::printf("[%6.2f]   retrato %s\n", t, f.c_str());
                }
                setPreviewOldHair(false);
                setPreviewFx(nullptr);
            }
        if (portraits) return true;
        SceneFx fx;
        FxFrame frame;
        effects(fx, frame);
        const PreviewFx pfx{&fx, &frame};
        setPreviewFx(&pfx);
        const bool ok = renderPreview(sc, images_, cam, 1280, 720, png);
        setPreviewFx(nullptr);
        std::printf("[%6.2f]   foto %s%s\n", t, png.c_str(), ok ? "" : " NO SE PUDO");
        return ok;
    }
    const Placement* placed(uint32_t ref) {
        const int pi = placementOf(ref);
        return pi >= 0 ? &scene_->placements[size_t(pi)] : extra(ref);
    }
    // --fotos-asiento: del primero que usa cada tipo de mueble, cuatro momentos: entrando (dos), sentado y saliendo.
    // Desde un lado, a unos dos pasos, donde no tape una pared
    struct Sit { uint32_t ref; SitPhase phase; float t, seconds; };
    std::vector<Sit> sitLog;
    void seatPhotos(float t, IdlePlayer& idles, const std::string& base) {
        for (const Sit& s : sitLog) {
            const Record* f = esm_.byFormId(world->baseOf(world->seatOf(s.ref)));
            if (!f || !scene_ || !placed(s.ref)) continue;
            const std::string kind = esm_.editorId(*f);
            auto shoot = [&](const char* what, float when) { shots_.push_back({s.ref, when, base + "_" + kind + "_" + what + ".png"}); };
            if (s.phase == SitPhase::kEnter && s.seconds > 0 && !sitter_.count(kind)) {
                sitter_[kind] = s.ref;
                shoot("1entra", s.t + s.seconds * 0.35f), shoot("2entra", s.t + s.seconds * 0.7f), shoot("3sentado", s.t + s.seconds + 1);
            } else if (s.phase == SitPhase::kExit && s.seconds > 0 && sitter_[kind] == s.ref && left_.insert(kind).second) {
                shoot("4sale", s.t + s.seconds * 0.3f), shoot("5sale", s.t + s.seconds * 0.65f), shoot("6de_pie", s.t + s.seconds + 0.1f);
            }
        }
        sitLog.clear();
        for (auto& [ref, when, file] : shots_) {
            const Placement* pl = placed(ref);
            if (when < 0 || t < when || !pl) continue;
            when = -1;
            const float* m = pl->m;
            const std::string key = file.substr(0, file.find_last_of("123456") - 1);
            if (!views_.count(key)) {
                float best = -1;
                for (int k = 0; k < 12; ++k) {
                    const float a = world->yawOf(ref) + 0.9f + float(k) * 0.5236f, o[3] = {m[12], m[13], m[14] + 80};
                    const float d[3] = {std::sin(a), std::cos(a), 0};
                    CollisionWorld::RayHit h;
                    float room = cw_->raycast(o, d, 190, h) ? h.t - 15 : 175;
                    const float low[3] = {o[0], o[1], o[2] - 18};  // que no se cuele por encima de una barra
                    if (cw_->raycast(low, d, 190, h)) room = std::min(room, h.t - 15);
                    if (room > best + 20) best = room, views_[key] = {o[0] + d[0] * room, o[1] + d[1] * room, o[2], a + 3.14159f};
                }
            }
            const std::array<float, 4>& v = views_[key];
            photo(t, idles, v.data(), v[3], file);
        }
    }
    void report() const {
        std::printf("andar en la escena:\n");
        for (const auto& [n, y] : tally_) {
            std::printf("  %-28s %5d pasos, %5d con los pies quietos", n.c_str(), y.steps, y.still);
            std::printf(", %.2f de pie por unidad andada%s", y.feet / std::max(1.0f, y.path), y.skin ? "" : " (huesos)");
            if (y.still) std::printf(" (desde %.1f s):", y.first);
            for (const auto& [w, c] : y.why) std::printf(" %s %d", w.c_str(), c);
            std::printf("\n");
        }
        for (const auto& [n, k] : rigid_) std::printf("  sin mover en la GPU: %s\n", n.c_str());
        for (uint32_t r : outside_) std::printf("  fuera de la escena: %s\n", formName(esm_, r).c_str());
        for (const std::string& l : seats_) std::printf("%s\n", l.c_str());
        std::printf("de pie en el asiento: %d veces\n", standingSeats_);
        for (const auto& [kf, q] : postures_)
            std::printf("postura;%s;%d;%d mal;cadera de %.0f a %.0f sobre el asiento;pies de %.0f a %.0f sobre el suelo\n", kf.c_str(), q.n, q.bad,
                        q.hip[0], q.hip[1], q.feet[0], q.feet[1]);
    }
    GameWorld* world = nullptr;

private:
    // Postura de un personaje como la pinta posePalettes (android/main.cpp), con la cabeza hacia quien mire
    bool posed(const CellScene& sc, size_t pi, float t, IdlePlayer& idles, const float eye[3], std::vector<NifXform>& w) {
        const Placement& p = sc.placements[pi];
        const int ri = sc.modelRig[size_t(p.model)];
        if (ri < 0) return false;
        const ActorRig& rig = sc.rigs[size_t(ri)];
        // El combate la tiene en su escena: la de la celda o la del que ha llegado de otra
        const CellScene* own = scene_.get();
        int at = int(pi);
        if (pi >= scene_->placements.size())
            for (auto& e : extras_)
                for (size_t k = 0; k < e->scene.placements.size(); ++k)
                    if (e->scene.placements[k].refId == p.refId) own = &e->scene, at = int(k);
        if (!combat.actorPose(own, at, w)) {
            rigWorld(rig, t + p.animPhase, w);
            idles.pose(p.refId, rig, t, p.animPhase, w);
        }
        float look[3];
        heads_.apply(p.refId, p.m, *rig.skeleton, world->lookPoint(p.refId, eye, look) ? look : nullptr, t, w);
        return true;
    }
    struct Shot { uint32_t ref; float when; std::string file; };
    std::vector<Shot> shots_;
    std::map<std::string, uint32_t> sitter_;
    std::set<std::string> left_;
    std::map<std::string, std::array<float, 4>> views_;  // una por mueble
    std::map<uint32_t, float> standing_;
    int standingSeats_ = 0;
    HeadLook heads_;
    std::vector<Image> images_;
    struct Last { float x, y, feet[3]; bool skin = false; };
    std::set<std::string> seats_;
    std::vector<std::pair<uint32_t, std::array<float, 4>>> pendingWalls_;
    struct Tally { int steps = 0, still = 0, skin = 0; float first = 0, path = 0, feet = 0; std::map<std::string, int> why; };
    const EsmFile& esm_;
    const GameData& data_;
    std::unique_ptr<CellScene> scene_;
    std::unique_ptr<CollisionWorld> cw_;
    uint32_t cell_ = 0;
    std::map<uint32_t, Last> last_;
    std::map<std::string, Tally> tally_;
    std::set<uint32_t> outside_;
    std::map<std::string, int> rigid_;  // formas con piel que las gafas pintarían quietas
};

class PartidaView : public GameView {
public:
    PartidaStage* stage = nullptr;
    VrPlayer* vr = nullptr;  // --jugador
    PartidaView(const EsmFile& esm, const std::string& esmPath) : esm_(esm) {
        std::string dir = esmPath;
        dir = gameDataDir(dir);
        // MenuVoices: lo que se dice en las conversaciones con el jugador (menú de temas)
        // Los DLC traen sus voces en "<DLC> - Main.bsa"
        std::vector<std::string> names = {"Fallout - Voices.bsa", "Fallout - MenuVoices.bsa"};
        for (size_t i = 1; i < esm.plugins().size(); ++i)
            for (const std::string& n : pluginSoundArchives(esm.plugins()[i])) names.push_back(n);
        for (const std::string& n : names) {
            auto a = std::make_unique<BsaArchive>();
            std::string err;
            if (a->open(dir + "/" + n, &err)) files_.addArchive(std::move(a));
            else std::printf("(sin %s: duración de las frases por su longitud)\n", n.c_str());
        }
        auto m = std::make_unique<BsaArchive>();
        std::string err;
        if (m->open(dir + "/Fallout - Meshes.bsa", &err)) meshes_.addArchive(std::move(m));
        const auto plugins = esm.plugins();
        for (size_t i = 1; i < plugins.size(); ++i)
            for (const std::string& n : pluginArchives(plugins[i])) {
                auto a = std::make_unique<BsaArchive>();
                if (a->open(dir + "/" + n, &err)) meshes_.addArchive(std::move(a));
            }
    }
    void log(const std::string& s) override { std::printf("[%6.2f] %s\n", t, s.c_str()); }
    void movePlayer(uint32_t, const std::string& cell, const float pos[3], float yaw) override {
        if (vr) vr->moved(pos, yaw);
        std::printf("[%6.2f]   jugador -> %s (%.0f, %.0f, %.0f) giro %.0f\n", t, cell.c_str(), pos[0], pos[1], pos[2],
                    yaw * 57.2958f);
    }
    void moveRef(uint32_t ref, const float pos[3], const float* rot) override {
        if (stage) stage->moveRef(ref, pos, rot);
        if (vr) vr->objectMoved(ref);
        // Los que andan (paquetes) se mueven en cada paso: como mucho una línea cada 2 s por personaje
        auto it = lastMove_.find(ref);
        if (it != lastMove_.end() && t - it->second < 2.0f) return;
        lastMove_[ref] = t;
        std::printf("[%6.2f]   %s -> (%.0f, %.0f, %.0f) %.0f°\n", t, formName(esm_, ref).c_str(), pos[0], pos[1], pos[2],
                    rot ? std::fmod(double(rot[2]) * 57.2958 + 360.0, 360.0) : 0.0);
    }
    void enableRef(uint32_t ref, bool on) override {
        if (stage) stage->enableRef(ref, on);
        std::printf("[%6.2f]   %s %s\n", t, formName(esm_, ref).c_str(), on ? "aparece" : "desaparece");
    }
    std::map<uint32_t, std::map<uint32_t, int>> said;  // quién ha dicho cada INFO y cuántas veces
    float speak(const SpeechLine& l) override {
        ++lines;
        if (l.response == 0) ++said[l.speaker][l.info];
        float d = -1;
        std::string file;
        if (files_.archiveCount() && !l.voiceFolder.empty()) {
            for (const auto* folder : {&l.voiceFolder, &l.baseVoiceFolder}) {
                if (!file.empty() || folder->empty()) break;
                for (const std::string& f : files_.listArchived(*folder))
                    if (f.size() >= l.voiceSuffix.size() &&
                        f.compare(f.size() - l.voiceSuffix.size(), std::string::npos, l.voiceSuffix) == 0) {
                        file = f;
                        break;
                    }
            }
            std::vector<uint8_t> bytes;
            f3::audio::Pcm pcm;
            if (!file.empty() && files_.readArchived(file, bytes) && f3::audio::decode(bytes.data(), bytes.size(), pcm))
                d = float(pcm.seconds());
            if (d > 0) ++voiced;
            else ++missing;
        }
        std::string shortFile = file.empty() ? "" : " [" + file.substr(file.find_last_of('\\') + 1) + "]";
        std::printf("[%6.2f]   %s (%s, INFO %08X) %.1f s: \"%s\"%s\n", t, l.speakerName.c_str(),
                    formName(esm_, l.speaker).c_str(), l.info, d, l.text.c_str(), shortFile.c_str());
        return d;
    }
    // Las mismas animaciones, asientos y fundidos que en las gafas: que existan los ficheros y se pidan cuando toca
    GameWorld* world = nullptr;
    int anims = 0, animsMissing = 0;
    IdlePlayer idles;
    float playAnim(uint32_t ref, const std::string& a) override {
        if (!idlesUp_) idles.init(&esm_, &meshes_), idlesUp_ = true;
        float d = idles.play(ref, a, t);
        if (a.empty()) {
            std::printf("[%6.2f]   %s deja su animación\n", t, formName(esm_, ref).c_str());
            return d;
        }
        ++(d < 0 ? animsMissing : anims);
        std::printf("[%6.2f]   anima %s: %s (%.1f s)%s\n", t, formName(esm_, ref).c_str(), a.c_str(), d, d < 0 ? " SIN FICHERO" : "");
        return d;
    }
    std::map<std::pair<uint32_t, int>, float> groups_;
    float animGroup(uint32_t ref, int group, float since) override {
        if (const float d = stage ? stage->playGroup(ref, group, since) : -1; d >= 0) return d;
        const uint32_t base = world ? world->baseOf(ref) : 0;
        auto [it, first] = groups_.try_emplace({base, group}, -1.0f);
        if (first && base) it->second = modelGroupTime(esm_, meshes_, base, group);
        return it->second;
    }
    int restGroup(uint32_t base) override { return modelRestGroup(esm_, meshes_, base); }
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override {
        return f3::furnitureMarks(esm_, meshes_, base, out);
    }
    float sit(uint32_t ref, SitPhase phase, const SeatClips& c) override {
        if (!idlesUp_) idles.init(&esm_, &meshes_), idlesUp_ = true;
        static const char* const what[] = {"deja el asiento", "se sienta", "está sentado", "se levanta"};
        const std::string& kf = phase == SitPhase::kExit ? c.exit : phase == SitPhase::kEnter ? c.enter : c.pose;
        if (ref == 0x14 && vr) vr->sat(phase);
        const float d = ref == 0x14 ? 0 : idles.sit(ref, phase, c, t);
        if (ref != 0x14 && stage) {
            stage->sitLog.push_back({ref, phase, t, d});
            stage->poseOf[ref] = c.pose.substr(c.pose.find_last_of('\\') + 1);
        }
        std::printf("[%6.2f]   %s %s %s (%.1f s)%s\n", t, formName(esm_, ref).c_str(), what[int(phase)],
                    kf.substr(kf.find_last_of('\\') + 1).c_str(), d,
                    (phase == SitPhase::kEnter || phase == SitPhase::kExit) && !kf.empty() && d <= 0 ? " SIN FICHERO" : "");
        float pos[3];
        if (phase != SitPhase::kExit && phase != SitPhase::kNone && world && onSeat && world->refPos(ref, pos))
            onSeat(ref, pos, world->yawOf(ref));
        return d;
    }
    std::function<void(uint32_t, const float*, float)> onSeat;  // --escena: dónde queda la pared
    bool playVideo(const std::string& file, std::function<void()> done) override {
        // Solo se comprueba que el vídeo está en Data\\Video
        FILE* f = std::fopen((videoDir + "/" + file).c_str(), "rb");
        std::printf("[%6.2f]   vídeo %s%s\n", t, file.c_str(), f ? "" : " NO ESTÁ");
        if (f) std::fclose(f);
        done();
        return f != nullptr;
    }
    std::string videoDir;
    bool exited = false;
    void exitGame() override {
        exited = true;
        std::printf("[%6.2f]   FIN: el juego vuelve al menú\n", t);
    }
    bool askName(const std::string&, std::function<void(const std::string&)> done) override {
        done("Prueba");
        return true;
    }
    void imageEffect(uint32_t imad, const std::string&, bool on) override {
        ImageEffect e;
        bool ok = loadImageEffect(esm_, imad, e);
        std::printf("[%6.2f]   efecto %s %s (%s, %.1f s, %d claves)\n", t, formName(esm_, imad).c_str(), on ? "empieza" : "acaba",
                    ok ? e.animated ? "animado" : "fijo" : "NO SE LEE", e.duration, int(e.fade.size() / 5));
    }
    void playSound(uint32_t soun, const float*) override {
        std::printf("[%6.2f]   suena %s\n", t, formName(esm_, soun).c_str());
    }
    void playerControls(bool on) override {
        std::printf("[%6.2f]   controles %s\n", t, on ? "activados" : "desactivados");
    }
    void setOpenState(uint32_t ref, bool open, bool) override {
        if (vr) vr->doorSet(ref, open);
        std::printf("[%6.2f]   puerta %s %s\n", t, formName(esm_, ref).c_str(), open ? "abierta" : "cerrada");
    }
    bool doorMoving(uint32_t ref) override { return vr && vr->doorMoving(ref); }
    void playerScale(float scale, bool toddler) override {
        std::printf("[%6.2f]   jugador: escala %.2f%s\n", t, scale, toddler ? ", anda como un bebé" : "");
    }
    void autosave() override {
        ++autosaves;
        std::printf("[%6.2f]   (guardado automático)\n", t);
    }
    float t = 0;
    int lines = 0, voiced = 0, missing = 0, autosaves = 0;

private:
    const EsmFile& esm_;
    f3::audio::SoundFiles files_;
    GameData meshes_;
    bool idlesUp_ = false;
    std::map<uint32_t, float> lastMove_;
};

void printCounts(const std::map<std::string, int>& counts) {
    std::vector<std::pair<int, std::string>> v;
    for (const auto& [f, n] : counts) v.push_back({n, f});
    std::sort(v.rbegin(), v.rend());
    std::printf("funciones del mundo llamadas (%zu distintas):", v.size());
    for (size_t i = 0; i < v.size(); ++i) std::printf("%s %s %d", i % 6 ? "," : "\n ", v[i].second.c_str(), v[i].first);
    std::printf("\n");
}

}  // namespace


// El piloto contesta a los menús del jugador: sube de nivel, abre cerraduras y terminales (sin fallar) y compra nada.
// false: es de los que se cierran sin más
static bool pilotMenu(f3::CharacterSystem& cs, f3::GameWorld& world, const f3::EsmFile& esm, float t) {
    using M = f3::CharacterMenus;
    const uint32_t ref = cs.menus().target();
    switch (cs.menus().kind()) {
        case M::kLevelUp: {
            cs.autoLevelUp();
            std::string perks;
            for (const auto& [id, rank] : cs.perkRanks()) perks += " " + cs.effects().perk(id)->edid + ":" + std::to_string(rank);
            std::printf("[%6.2f]   (piloto) sube al nivel %d; ventajas:%s\n", t, cs.player().level(), perks.c_str());
            break;
        }
        case M::kLockpick:
            std::printf("[%6.2f]   (piloto) abre la cerradura de %s con la ganzúa\n", t, formName(esm, ref).c_str());
            world.lockPicked(ref);
            break;
        case M::kHack:
            std::printf("[%6.2f]   (piloto) piratea %s\n", t, formName(esm, ref).c_str());
            world.terminalDone(ref, true);
            break;
        default: return false;
    }
    cs.closeMenu();
    return true;
}

int scriptCommand(const std::string& cmd, int argc, char** argv) {
    static const std::set<std::string> mine = {"quests", "quest", "script", "dialog", "opderive", "opcount",
                                               "scriptcheck", "opall", "usos", "etapa", "partida", "vmcheck", "refs", "pack", "info", "condiciones"};
    if (!mine.count(cmd)) return -1;
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    QuestDb db;
    if (cmd != "script" && !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

    if (cmd == "etapa") {
        if (argc < 5) return 2;
        const Quest* q = db.questByEdid(argv[3]);
        if (!q) { std::fprintf(stderr, "no está la misión %s\n", argv[3]); return 1; }
        PrintWorld world(esm, false);
        QuestRuntime rt(esm, db, &world);
        rt.log = [&](const std::string& s) { world.flush(); std::printf("%s\n", s.c_str()); };
        rt.newGame();
        rt.setStage(q->formId, uint16_t(std::atoi(argv[4])));
        world.flush();
        printCounts(world.counts);
        return 0;
    }

    if (cmd == "partida") {
        // Partida nueva con el mundo de verdad (src/world/game_world): CG00 desde el principio, el tiempo pasando,
        // las frases con su duración (la de la voz si está Fallout - Voices.bsa junto al ESM) y los menús
        // contestados solos al cabo de 1 s (botón 0; con --mujer, el 1 en la elección de sexo).
        float total = argc > 3 ? float(std::atof(argv[3])) : 60.0f;
        float step = argc > 4 && argv[4][0] != '-' ? float(std::atof(argv[4])) : 0.05f;
        bool female = false, plugs = true, staged = false;
        std::string loadFrom, saveTo, goTo, startCell, seatShots, vrSteps;
        int startHour = -1;
        float saveAt = -1, saveEvery = 0, nextCheck = 0;
        int roundTrips = 0, badTrips = 0;
        std::vector<std::string> follow;
        bool pushOn = false, skipLines = false, stay = false;
        bool pipboy = false;  // --pipboy: al final, las páginas nuevas del Pip-Boy (GENERAL, MISIONES, MAPA)
        std::vector<std::string> preferButtons;
        float stuckAfter = 300;
        std::vector<std::pair<std::string, int>> setFirst;
        std::vector<std::pair<float, std::string>> photos;  // --foto segundo fichero.png (con --escena)
        std::string lookAt;  // --mirar
        bool likeVr = true;                    // --exacto lo quita
        float headTurn = 110 / 57.29578f;      // --cabeza
        std::vector<std::pair<float, std::string>> portraits;  // --retratos segundo base
        std::vector<float> standUps;  // --levantarse segundo: el jugador se levanta y se aparta del asiento
        std::vector<std::pair<float, std::string>> grabs;  // --agarrar EDID segundo: lo coge en ese momento y lo suelta 3 s después
        std::vector<std::pair<float, uint32_t>> drops;
        std::vector<std::pair<float, std::string>> defeats;
        std::vector<std::pair<float, std::string>> activations;  // --activar EDID segundo: el jugador lo activa en ese momento
        float walkFrom = -1;  // --recorrido
        std::vector<std::array<float, 3>> route;
        size_t routeAt = 0;
        int answer = -1;  // --respuesta
        int maxRepeats = 0;  // --max-repes
        std::string until = "CG02";  // se para cuando se hace SetStage <until> 0
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) == "--mujer") female = true;
            if (std::string(argv[i]) == "--sin-enchufes") plugs = false;
            if (std::string(argv[i]) == "--escena") staged = true;
            if (std::string(argv[i]) == "--jugador" && i + 1 < argc) {  // los pasos, o un fichero con uno por línea
                vrSteps = argv[++i], staged = stay = true;
                if (std::ifstream f(vrSteps); f) {
                    vrSteps.clear();
                    for (std::string line; std::getline(f, line);) vrSteps += line.substr(0, line.find('#')) + ";";
                }
            }
            if (std::string(argv[i]) == "--celda" && i + 1 < argc) startCell = argv[++i];
            if (std::string(argv[i]) == "--hora" && i + 1 < argc) startHour = std::atoi(argv[++i]);
            if (std::string(argv[i]) == "--fotos-asiento" && i + 1 < argc) seatShots = argv[++i];
            if (std::string(argv[i]) == "--ir-a" && i + 1 < argc) goTo = argv[++i];
            else if (std::string(argv[i]) == "--cargar" && i + 1 < argc) loadFrom = argv[++i];
            else if (std::string(argv[i]) == "--guardar" && i + 2 < argc) saveAt = float(std::atof(argv[++i])), saveTo = argv[++i];
            else if (std::string(argv[i]) == "--guardar-cada" && i + 1 < argc) nextCheck = saveEvery = float(std::atof(argv[++i]));
            else if (std::string(argv[i]) == "--saltar") pushOn = true;
            else if (std::string(argv[i]) == "--pasar-frases") skipLines = true;
            else if (std::string(argv[i]) == "--quieto") stay = true;
            else if (std::string(argv[i]) == "--exacto") likeVr = false;
            else if (std::string(argv[i]) == "--cabeza" && i + 1 < argc) headTurn = float(std::atof(argv[++i])) / 57.29578f;
            else if (std::string(argv[i]) == "--mirar" && i + 1 < argc) lookAt = argv[++i];
            else if (std::string(argv[i]) == "--respuesta" && i + 1 < argc) answer = std::atoi(argv[++i]);
            else if (std::string(argv[i]) == "--max-repes" && i + 1 < argc) maxRepeats = std::atoi(argv[++i]);
            else if (std::string(argv[i]) == "--recorrido" && i + 2 < argc) {
                walkFrom = float(std::atof(argv[++i]));
                for (float x, y, z = NAN; i + 1 < argc && std::sscanf(argv[i + 1], "%f,%f,%f", &x, &y, &z) >= 2; ++i, z = NAN)
                    route.push_back({x, y, z});
            }
            else if (std::string(argv[i]) == "--pipboy") pipboy = true;
            else if (std::string(argv[i]) == "--boton" && i + 1 < argc) preferButtons.push_back(argv[++i]);
            else if (std::string(argv[i]) == "--atasco" && i + 1 < argc) stuckAfter = float(std::atof(argv[++i]));
            else if (std::string(argv[i]) == "--inicio" && i + 2 < argc) setFirst.push_back({argv[i + 1], std::atoi(argv[i + 2])}), i += 2;
            else if (std::string(argv[i]) == "--mision" && i + 1 < argc) {
                std::string all = argv[++i];
                for (size_t a = 0, b; a <= all.size(); a = b + 1) {
                    b = std::min(all.find(',', a), all.size());
                    if (b > a) follow.push_back(all.substr(a, b - a));
                }
            }
            else if (std::string(argv[i]) == "--foto" && i + 2 < argc) photos.push_back({float(std::atof(argv[i + 1])), argv[i + 2]}), i += 2;
            else if (std::string(argv[i]) == "--retratos" && i + 2 < argc) portraits.push_back({float(std::atof(argv[i + 1])), argv[i + 2]}), i += 2;
            else if (std::string(argv[i]) == "--hasta" && i + 1 < argc) until = argv[++i];
            else if (std::string(argv[i]) == "--levantarse" && i + 1 < argc) standUps.push_back(float(std::atof(argv[++i])));
            else if (std::string(argv[i]) == "--agarrar" && i + 2 < argc) grabs.push_back({float(std::atof(argv[i + 2])), argv[i + 1]}), i += 2;
            else if (std::string(argv[i]) == "--derrotar" && i + 2 < argc) defeats.push_back({float(std::atof(argv[i + 2])), argv[i + 1]}), i += 2;
            else if (std::string(argv[i]) == "--activar" && i + 2 < argc) activations.push_back({float(std::atof(argv[i + 2])), argv[i + 1]}), i += 2;
        }
        PartidaView view(esm, argv[2]);
        GameWorld world(esm, db, view);
        // El jugador de prueba pisa el suelo (la malla de navegación, en interiores): sin esto iba en línea recta hacia la
        // altura de lo que buscaba, o no cambiaba de altura al bajar una escalera. false: aquí no hay malla
        NavWorld floors(esm);
        auto onFloor = [&](float at[3]) {
            const uint32_t cell = world.refCell(QuestRuntime::kPlayerRef);
            if (!cell) return false;
            const NavWorld::Spot spot = floors.locate({cell}, at, 150);
            if (!spot || std::hypot(spot.p[0] - at[0], spot.p[1] - at[1]) > 40) return false;
            at[2] = spot.p[2];
            return true;
        };
        view.world = &world;
        {
            std::string dir = argv[2];
            size_t sl = dir.find_last_of("/\\");
            view.videoDir = (sl == std::string::npos ? std::string(".") : dir.substr(0, sl)) + "/Video";
        }
        // Enchufes de los otros hilos (src/world/hooks.h): el personaje (valores de actor, inventario, libro
        // S.P.E.C.I.A.L., habilidades) y el editor de cara sin pantalla. Los menús del personaje se cierran solos
        // al cabo de 1 s, como los de mensajes. El combate sigue con el de por defecto: sin escena no hay a quién.
        CharacterSystem character(esm);
        GameData faceData;
        std::unique_ptr<RaceMenuAuto> race;
        std::unique_ptr<PartidaStage> stage;
        if (plugs) {
            std::string err2;
            if (!character.load(&err2)) { std::fprintf(stderr, "error: %s\n", err2.c_str()); return 1; }
            std::string dir = argv[2];
            size_t sl = dir.find_last_of("/\\");
            dir = sl == std::string::npos ? "." : dir.substr(0, sl);
            // También los de los DLC: sin ellos la mansión de Point Lookout no tiene suelo
            if (!openGameArchives(esm, dir, faceData, &err2)) { std::fprintf(stderr, "error: %s\n", err2.c_str()); return 1; }
            FaceState::get().reset();
            race = std::make_unique<RaceMenuAuto>(esm, faceData);
            race->hold = 1;
            race->log = [&](const std::string& l) { std::printf("[%6.2f]   (cara) %s\n", view.t, l.c_str()); };
            character.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
            GameHooks h;
            h.actors = &character;
            h.character = &character;
            h.race = race.get();
            if (staged) {
                stage = std::make_unique<PartidaStage>(esm, faceData);
                stage->world = &world;
                h.combat = &stage->combat;
                view.stage = stage.get();
                view.onSeat = [s = stage.get()](uint32_t r, const float* p, float y) { s->wall(r, p, y); };
            }
            world.setHooks(h);
            world.alwaysPersuade = true;
        }
        std::unique_ptr<VrPlayer> vr;
        if (!vrSteps.empty() && stage) {
            vr = std::make_unique<VrPlayer>(esm, db, world, vrSteps);
            vr->scene = [s = stage.get()] { return s->scene(); };
            vr->collision = [s = stage.get()] { return s->collision(); };
            vr->setCharacter(&character);
            vr->down = [s = stage.get()](uint32_t r) {
                for (const Combatant& c : s->combat.combatants())
                    if (c.ref == r) return c.state == Combatant::kDown || c.state == Combatant::kDead;
                return false;
            };
            view.vr = vr.get();
        }
        float charMenuTime = 0;
        if (!loadFrom.empty()) {
            std::vector<uint8_t> bytes;
            FILE* f = std::fopen(loadFrom.c_str(), "rb");
            if (f) {
                uint8_t buf[65536];
                while (size_t n = std::fread(buf, 1, sizeof buf, f)) bytes.insert(bytes.end(), buf, buf + n);
                std::fclose(f);
            }
            SaveHeader head;
            // Como al continuar desde el título en las gafas: el Refugio ya está montado cuando se carga la partida
            if (stage) {
                if (const Record* v = esm.byEditorId("Vault101d")) stage->enter(v->formId);
                stage->combat.tick(step);
            }
            if (!readSaveHeader(bytes, head, &err) || !world.loadGame(bytes, &err)) {
                std::fprintf(stderr, "no se pudo cargar %s: %s\n", loadFrom.c_str(), err.c_str());
                return 1;
            }
            view.t = float(head.played);
        } else if (!(startCell.empty() ? world.newGame() : world.newGame(startCell, "DialogueMegaton"))) return 1;
        if (startHour >= 0) world.passTime(std::fmod(startHour - world.hour() + 24, 24.0f));
        // Pruebas en el mismo exterior (p. ej. --ir-a AlienRadioBeaconREF con una partida del Yermo).
        if (!goTo.empty()) {
            const Record* dest = esm.byEditorId(goTo);
            float pos[3];
            if (!dest || !world.refPos(dest->formId, pos)) return 1;
            world.setPlayerPos(pos, world.playerYaw());
        }
        const Quest* goal = db.questByEdid(until);
        std::set<uint32_t> announced;
        float menuTime = 0;
        // Piloto automático (CG01 en adelante): con los controles activados, el jugador anda hacia el primer
        // objetivo mostrado y sin cumplir que tiene destino y lo activa al llegar (a un personaje, le habla). Si
        // un objetivo tiene varios destinos, va de uno en uno. Si ningún objetivo tiene destino, va al disparador
        // más cercano en el que aún no ha estado. En los menús de diálogo elige la primera opción que aún no ha
        // elegido (y si ya las ha probado todas, la última: adiós).
        std::set<uint32_t> visited;
        std::map<uint32_t, float> activatedAt, approachedAt;
        uint32_t committed = 0;  // disparador elegido: se va hasta él (40 s como mucho) aunque alguien quiera hablar
        float committedAt = 0;
        std::set<std::pair<uint32_t, uint32_t>> lastShown;
        float anchor[3] = {0, 0, 0};  // dónde estaba el jugador al cambiar los objetivos
        std::set<std::string> chosen;
        std::map<std::string, int> msgSeen;
        uint32_t lastTarget = 0;
        float lastShot = -10, spin = 0;
        uint32_t shotAt = 0, stageWeapon = 0, vrShot = 0;  // --escena
        const Quest* cg01 = db.questByEdid("CG01");
        QuestPilot pilot(esm, db, world, character);
        // Pruebas de escenas: solo responder, sin desplazarse ni ganar combates automáticamente.
        if (stay) world.combatHooks().autoKillSeconds = total + 1;
        pilot.push = pushOn;
        pilot.prefer = preferButtons;
        pilot.stuckAfter = stuckAfter;
        for (const std::string& n : follow)
            if (const Quest* q = db.questByEdid(n)) pilot.quests.push_back(q->formId);
        for (const auto& [n, st] : setFirst)
            if (const Quest* q = db.questByEdid(n)) world.quests().setStage(q->formId, uint16_t(st));
        auto outside = [&] { return !follow.empty() && !world.inCharGen(); };
        // El piloto atraviesa las paredes: los disparadores de una misión que aún no corre están detrás de una puerta que el
        // juego tiene cerrada (los del examen, en el cumpleaños: CG02AtriumDoor solo la abre el Supervisor)
        auto notYet = [&](uint32_t tr) {
            const Record* b = esm.byFormId(world.baseOf(tr));
            const Quest* q = b ? db.questByEdid(esm.editorId(*b).substr(0, 4)) : nullptr;
            return q && !world.quests().running(q->formId);
        };
        // Como en las gafas: cada fotograma llega dónde está la cabeza (con su vaivén), el giro del cuerpo y el de la cabeza
        float room = 0, roomSent = 1e9f, sway[2] = {0, 0}, sentPos[2] = {1e9f, 1e9f};
        auto likeHeadset = [&] {
            float me[3];
            if (!world.refPos(QuestRuntime::kPlayerRef, me)) return;
            // El juego lo ha puesto en otro sitio o girado (puerta, asiento, guion): se mira a donde dice, con la cabeza ya girada
            if (std::fabs(world.playerYaw() - roomSent) > 1e-4f) room = std::remainder(world.playerYaw() - headTurn, 6.2831853f), spin = world.playerYaw();
            const bool moved = std::hypot(me[0] - sentPos[0], me[1] - sentPos[1]) > 60;
            const float reach = world.playerSitting() ? 18.0f : 6.0f;
            const float now[2] = {reach * std::sin(view.t * 0.7f), reach * std::sin(view.t * 0.45f + 1)};
            for (int k = 0; k < 2; ++k) me[k] += now[k] - (moved ? 0 : sway[k]), sway[k] = now[k], sentPos[k] = me[k];
            world.setPlayerPos(me, room);
            roomSent = room;
            world.setPlayerLook(spin);
        };
        auto autopilot = [&]() {
            // Objetivos nuevos: los disparadores se pueden volver a pisar ("Sal de la clase")
            if (world.objectivesShown() != lastShown) {
                lastShown = world.objectivesShown();
                visited.clear();
                world.refPos(QuestRuntime::kPlayerRef, anchor);
            }
            for (uint32_t tr : world.triggers())
                if (world.playerInside(tr)) visited.insert(tr);

            if (world.menuOpen() || !world.controlsEnabled() || world.conversationWith() ||
                (cg01 && !world.quests().stageDone(cg01->formId, 0)))
                return;
            uint32_t target = 0;
            bool objTarget = false;  // destino de un objetivo (marcador...)
            uint32_t blocked = 0;    // destino ya usado sin éxito ("se activa desde otro sitio")
            for (const auto& k : world.objectivesShown()) {
                if (world.objectivesDone().count(k) || target) continue;
                auto qi = db.quests.find(k.first);
                if (qi == db.quests.end()) continue;
                for (const QuestObjective& o : qi->second.objectives) {
                    if (uint32_t(o.index) != k.second) continue;
                    for (const auto& tg : o.targets) {
                        if (!world.enabled(tg.ref) || world.combatHooks().isDead(tg.ref)) continue;
                        auto a = activatedAt.find(tg.ref);
                        if (a != activatedAt.end() && view.t - a->second < 20.0f) {
                            if (world.refCell(tg.ref) == world.refCell(QuestRuntime::kPlayerRef) && world.hasActivate(tg.ref)) blocked = tg.ref;
                            continue;
                        }
                        target = tg.ref;
                        objTarget = true;
                        break;
                    }
                }
            }
            float me[3], to[3];
            world.refPos(QuestRuntime::kPlayerRef, me);
            bool approach = false;  // solo acercarse (le habla él)
            // Tras cruzar una puerta ya no se persigue un disparador de la celda anterior.
            if (committed && world.refCell(committed) != world.playerCell()) committed = 0;
            if (!target && committed && !visited.count(committed) && view.t - committedAt < 40.0f) target = committed;
            // Destino que no se deja usar: probar lo que se puede usar cerca (paneles, terminales, interruptores)
            if (!target && blocked) {
                float bp[3], best = 1500.0f * 1500.0f;
                world.refPos(blocked, bp);
                for (uint32_t u : world.usablesInPlayerCell()) {
                    auto a = activatedAt.find(u);
                    if (u == blocked || (a != activatedAt.end() && view.t - a->second < 60.0f)) continue;
                    float up[3];
                    if (!world.refPos(u, up)) continue;
                    float d = (up[0] - bp[0]) * (up[0] - bp[0]) + (up[1] - bp[1]) * (up[1] - bp[1]);
                    if (d < best) best = d, target = u;
                }
            }
            if (!target) {
                // Quien quiere hablar: una vez cada 30 s (si no dice nada, se sigue con lo demás)
                for (uint32_t w : world.wantToTalk()) {
                    auto a = approachedAt.find(w);
                    if (a != approachedAt.end() && view.t - a->second < 30.0f) continue;
                    float wp[3];
                    if (world.refPos(w, wp) && std::hypot(wp[0] - me[0], wp[1] - me[1]) < 100.0f) approachedAt[w] = view.t;
                    target = w, approach = true;
                    break;
                }
            }
            if (!target) {
                float best = 1e9f;
                for (uint32_t tr : world.triggers()) {
                    if (notYet(tr)) continue;
                    if (visited.count(tr) || !world.refPos(tr, to)) continue;
                    float d = std::hypot(to[0] - anchor[0], to[1] - anchor[1]);  // cerca de donde salió el objetivo
                    if (d < best) best = d, target = tr;
                }
                if (target && target != committed) committed = target, committedAt = view.t;
            }
            // Objetivo sin destino con un mueble libre cerca ("Siéntate"): ir a sentarse
            bool sitTarget = false;
            if (!world.playerSitting()) {
                bool undirected = false;
                for (const auto& k : world.objectivesShown()) {
                    if (world.objectivesDone().count(k)) continue;
                    auto qi = db.quests.find(k.first);
                    if (qi == db.quests.end()) continue;
                    for (const QuestObjective& o : qi->second.objectives)
                        if (uint32_t(o.index) == k.second && o.targets.empty() && !o.text.empty() &&
                            lower(o.text).find("sit") != std::string::npos)
                            undirected = true;
                }
                if (undirected)
                    if (uint32_t ch = world.freeFurnitureNear(me, 600.0f)) target = ch, approach = false, sitTarget = true;
            }
            // Destino en otra celda: primero la puerta que lleva hacia ella
            uint32_t door = 0;
            if (target && world.refCell(target) && world.refCell(target) != world.refCell(QuestRuntime::kPlayerRef))
                if ((door = world.doorToward(world.refCell(target)))) target = door;
            if (!target || !world.refPos(target, to)) return;
            // "Ponte junto a X": si hay un disparador cerca del personaje del objetivo, se va al disparador
            if (world.isActor(target) && !approach)
                for (uint32_t tr : world.triggers()) {
                    float tp[3];
                    if (world.refPos(tr, tp) && std::hypot(tp[0] - to[0], tp[1] - to[1]) < 120.0f) {
                        target = tr;
                        std::memcpy(to, tp, sizeof(to));
                        break;
                    }
                }
            if (target != lastTarget) {
                std::printf("[%6.2f]   (piloto) el jugador va hacia %s\n", view.t, formName(esm, target).c_str());
                lastTarget = target;
            }
            float dx = to[0] - me[0], dy = to[1] - me[1], d = std::hypot(dx, dy);
            // Dianas y criaturas: se dispara desde cerca (una vez por segundo)
            bool shoot = !approach && world.playerWeapon() && world.shootable(target) &&
                         (!world.isActor(target) || world.isCreature(target));
            bool usable = !approach && !shoot && (world.hasActivate(target) || world.isActor(target) || sitTarget ||
                                                     world.isTerminal(target));
            // Con la escena, un armario tumbado o una caja paran el tiro a una cucaracha: se acerca más, como un jugador
            const float shotRange = stage && world.isCreature(target) ? 150.0f : 400.0f;
            if (shoot && d < shotRange) {
                if (view.t - lastShot >= 1.0f) {
                    lastShot = view.t;
                    float eye[3] = {me[0], me[1], me[2] + 50.0f};
                    float dir[3] = {to[0] - eye[0], to[1] - eye[1], to[2] + 10.0f - eye[2]};
                    std::printf("[%6.2f]   (piloto) el jugador dispara a %s\n", view.t, formName(esm, target).c_str());
                    shotAt = target;
                    if (!stage) world.playerFired(0, eye, dir);
                }
                return;
            }
            float speed = world.playerToddler() ? 100.0f : 250.0f;
            bool isTrigger = false;
            for (uint32_t tr : world.triggers()) isTrigger = isTrigger || tr == target;
            float stop = isTrigger ? 4.0f : 30.0f;  // a un disparador se entra hasta el centro
            if (likeVr && isTrigger && world.playerInside(target)) stop = 25.0f;  // ya está dentro: no afina más
            if (d > stop) {
                float s = std::min(d - stop + 1.0f, speed * step);
                me[0] += dx / d * s;
                me[1] += dy / d * s;
                if (!onFloor(me)) me[2] += (to[2] - me[2]) * std::min(1.0f, s / std::max(d, 1.0f));
                world.standUp();  // anda: como el stick en las gafas
                spin = std::atan2(dx, dy);
                world.setPlayerPos(me, likeVr ? room : spin);
            } else {
                // Ha llegado: mira alrededor despacio (algunos disparadores piden mirar hacia alguien)
                spin += 0.8f * step;
                world.setPlayerPos(me, likeVr ? room : spin);
                // Un marcador de objetivo al que se llega sin que pase nada: 20 s a los disparadores de alrededor
                if (objTarget && !usable && !door && !activatedAt.count(target)) {
                    activatedAt[target] = view.t;
                    std::memcpy(anchor, me, sizeof(anchor));
                    visited.clear();
                }
            }
            if (door && d < 90.0f) {
                std::printf("[%6.2f]   (piloto) el jugador cruza %s\n", view.t, formName(esm, door).c_str());
                world.useTeleportDoor(door);
                return;
            }
            auto a = activatedAt.find(target);
            if (usable && world.activationEnabled() && d < 90.0f && (a == activatedAt.end() || view.t - a->second >= 20.0f)) {
                std::printf("[%6.2f]   (piloto) el jugador activa %s\n", view.t, formName(esm, target).c_str());
                activatedAt[target] = view.t;
                world.activate(target);
            }
        };
        for (; view.t < total && !view.exited; view.t += step) {  // tras el final (ExitGame) no hay más partida
            for (auto& [when, edid] : grabs)
                if (when >= 0 && view.t >= when) {
                    when = -1;
                    const Record* r = esm.byEditorId(edid);
                    if (!r) continue;
                    const std::vector<uint32_t> can = world.grabCandidates(), use = world.usables();
                    const bool ok = std::find(can.begin(), can.end(), r->formId) != can.end();
                    std::printf("[%6.2f]   (prueba) %s: %s, se puede agarrar: %s, se activa: %s\n", view.t, edid.c_str(),
                                world.useText(r->formId).c_str(), ok ? "sí" : "NO",
                                std::find(use.begin(), use.end(), r->formId) != use.end() ? "SÍ" : "no");
                    world.grabbed(r->formId, true);
                    drops.push_back({view.t + 3, r->formId});
                }
            for (auto& [when, id] : drops)
                if (when >= 0 && view.t >= when) when = -1, world.grabbed(id, false);
            for (auto& [when, edid] : defeats)
                if (when >= 0 && view.t >= when) {
                    when = -1;
                    const Record* r = esm.byEditorId(edid);
                    if (!r) return 1;
                    world.combatHooks().kill(r->formId, QuestRuntime::kPlayerRef);
                }
            for (auto& [when, edid] : activations)
                if (when >= 0 && view.t >= when) {
                    when = -1;
                    const Record* r = esm.byEditorId(edid);
                    float me[3] = {0, 0, 0}, it[3] = {0, 0, 0};
                    world.refPos(QuestRuntime::kPlayerRef, me);
                    if (r) world.refPos(r->formId, it);
                    const bool ok = r && world.activationEnabled() && world.activate(r->formId);  // como GameVr::activate
                    std::printf("[%6.2f]   (prueba) el jugador activa %s a %.0f unidades: %s\n", view.t, edid.c_str(),
                                std::hypot(it[0] - me[0], it[1] - me[1]), ok ? "sí" : "NO");
                }
            for (float& when : standUps)
                if (when >= 0 && view.t >= when) {
                    when = -1;
                    float me[3] = {0, 0, 0};
                    world.refPos(QuestRuntime::kPlayerRef, me);
                    world.standUp();
                    me[0] += 80;
                    world.setPlayerPos(me, 0);
                    std::printf("[%6.2f]   (prueba) el jugador se levanta: sentado %d\n", view.t, world.sitting(QuestRuntime::kPlayerRef) ? 1 : 0);
                }
            if (likeVr && !stay && !outside()) likeHeadset();
            if (!lookAt.empty()) {  // la cabeza gira hacia él; el cuerpo, no
                const Record* r = esm.byEditorId(lookAt);
                float me[3], it[3];
                if (r && world.refPos(QuestRuntime::kPlayerRef, me) && world.refPos(r->formId, it))
                    world.setPlayerLook(std::atan2(it[0] - me[0], it[1] - me[1]));
            }
            // Como en las gafas: se puede andar mientras alguien habla, pero no con un menú abierto
            if (walkFrom >= 0 && view.t >= walkFrom && routeAt < route.size() && !world.menuOpen() && world.controlsEnabled()) {
                float me[3];
                world.refPos(QuestRuntime::kPlayerRef, me);
                const float dx = route[routeAt][0] - me[0], dy = route[routeAt][1] - me[1], d = std::hypot(dx, dy);
                const float k = d > 1 ? std::min(1.0f, 250.0f * step / d) : 1.0f;
                me[0] += dx * k, me[1] += dy * k;
                if (!std::isnan(route[routeAt][2])) me[2] = route[routeAt][2];
                onFloor(me);
                world.setPlayerPos(me, std::atan2(dx, dy));
                if (d < 10) std::printf("[%6.2f]   (prueba) el jugador llega a (%.0f, %.0f, %.0f)\n", view.t, me[0], me[1], me[2]), ++routeAt;
            }
            if (race) race->tick(step);
            if (stage) {
                world.cellReady(stage->enter(world.refCell(QuestRuntime::kPlayerRef)));
                PlayerCombatInput pi;
                world.refPos(QuestRuntime::kPlayerRef, pi.feet);
                std::memcpy(pi.eye, pi.feet, sizeof(pi.eye));
                pi.eye[2] += 90;
                pi.fight = true;
                if (character.playerWeapon() != stageWeapon && !(vr && stageWeapon == 0x1F4)) {
                    stageWeapon = character.playerWeapon();
                    if (stageWeapon) stage->combat.equipPlayerWeapon(stageWeapon);
                    else stage->combat.unequipPlayerWeapon();
                }
                if (vr && vr->shooting() && world.fightingEnabled() && view.t - lastShot > 0.5f) {  // al que tenga a la vista
                    shotAt = vr->shooting() == QuestRuntime::kPlayerRef ? 0 : vr->shooting();
                    float nearest = 1500;
                    for (const Combatant& c : stage->combat.combatants()) {
                        if (shotAt || c.off || c.state == Combatant::kDead || c.state == Combatant::kDown || !world.hostile(c.ref, QuestRuntime::kPlayerRef)) continue;
                        const float d = std::hypot(c.pos[0] - pi.eye[0], c.pos[1] - pi.eye[1], c.pos[2] - pi.eye[2]);
                        if (d < nearest && stage->combat.canSee(c, pi.eye)) nearest = d, vrShot = c.ref;
                    }
                    if (!shotAt) shotAt = std::exchange(vrShot, 0u);
                    // No se dispara con un amigo en medio: se vuelve contra el jugador
                    float aimAt[3];
                    if (shotAt && world.refPos(shotAt, aimAt)) {
                        const float ax = aimAt[0] - pi.eye[0], ay = aimAt[1] - pi.eye[1], l2 = std::max(1.0f, ax * ax + ay * ay);
                        for (const Combatant& c : stage->combat.combatants()) {
                            if (!shotAt || c.ref == shotAt || c.off || c.state == Combatant::kDead || world.hostile(c.ref, QuestRuntime::kPlayerRef)) continue;
                            const float bx = c.pos[0] - pi.eye[0], by = c.pos[1] - pi.eye[1], k = (bx * ax + by * ay) / l2;
                            if (k > 0 && k < 1.5f && std::hypot(bx - k * ax, by - k * ay) < 110) shotAt = 0;
                        }
                    }
                    if (shotAt) lastShot = view.t, std::printf("[%6.2f]   (jugador) dispara a %s, le quedan %d\n", view.t, formName(esm, shotAt).c_str(), stage->combat.clip());
                }
                if (vr && vr->shooting() && stage->combat.clip() <= 0 && stage->combat.playerWeapon()) {  // ni quién lleva balas
                    if (!stage->combat.reserve()) stage->combat.addAmmo(stage->combat.playerWeapon()->ammo, 1000);
                    pi.reload = true;
                }
                if (vr && vr->shooting()) character.restoreAV(QuestRuntime::kPlayerRef, av::Health, 1000);  // aquí se mira la misión, no quién gana
                if (shotAt && view.t - lastShot < 0.1f) {
                    // Como con el mando: la boca del arma delante del jugador y el gatillo
                    float at[3];
                    world.refPos(shotAt, at);
                    const bool body = std::any_of(stage->combat.combatants().begin(), stage->combat.combatants().end(), [&](const Combatant& c) { return c.ref == shotAt; });
                    // A un objeto, con el arma a la altura de los ojos de un adulto: se tira por encima de una media puerta
                    for (int k = 0; k < 3; ++k) pi.muzzle[k] = pi.eye[k] + (k == 2 ? (body ? -20.0f : vr ? vr->gunHeight() - 90 : 20.0f) : 0.0f);
                    at[2] += body ? 65.0f : vr ? vr->aimHeight() : 6.0f;  // al pecho
                    float l = 0;
                    for (int k = 0; k < 3; ++k) pi.aim[k] = at[k] - pi.muzzle[k], l += pi.aim[k] * pi.aim[k];
                    for (float& v : pi.aim) v /= std::sqrt(l);
                    // La mano, junto a la boca: sin ella el tiro salía de la primera pared entre el origen de la celda y el arma
                    std::memcpy(pi.grip, pi.muzzle, sizeof(pi.grip));
                    pi.weaponPose = true;
                    pi.trigger = 1;
                }
                if (vr) {
                    pi.fight = world.fightingEnabled();
                    if (float at[3]; vr->punching() && world.refPos(vr->punching(), at)) {  // la mano, de lado a lado del pecho
                        for (float* p : {pi.grip, pi.tip}) std::memcpy(p, at, sizeof(at)), p[2] += world.seatOf(vr->punching()) ? 45.0f : 70.0f;
                        const float side = std::fmod(view.t, 1.0f) < 0.5f ? 25.0f : -25.0f;
                        pi.grip[0] -= side, pi.tip[0] += side;
                        pi.weaponPose = true, pi.trigger = 1;
                        if (!stageWeapon) stage->combat.equipPlayerWeapon(stageWeapon = 0x1F4);  // los puños
                    }
                }
                stage->combat.playerInput(pi);
            }
            // Simula una pulsación de A por frase, sin elegir las respuestas del menú.
            if (skipLines && world.skipDialogueLine()) std::printf("[%6.2f]   A: frase pasada\n", view.t);
            if (vr) vr->frame(view.t, step);
            if (vr && vr->over()) break;
            world.tick(step);
            if (stage) stage->updateExtras(step), stage->measure(view.t, step, view.idles), stage->crowd(view.t, step);
            if (stage) {
                float eye[3];
                world.refPos(QuestRuntime::kPlayerRef, eye);
                eye[2] += 90;  // de niño, como en el combate de aquí
                stage->turnHeads(view.t, view.idles, eye);
                for (auto& [when, file] : photos)
                    if (when >= 0 && view.t >= when) when = -1, stage->photo(view.t, view.idles, eye, world.playerYaw(), file);
                for (auto& [when, file] : portraits)
                    if (when >= 0 && view.t >= when) when = -1, stage->photo(view.t, view.idles, eye, world.playerYaw(), file, true);
                if (!seatShots.empty()) stage->seatPhotos(view.t, view.idles, seatShots);
            }
            if (plugs) {
                character.tick(step);
                if (character.menus().open() && !(vr && vr->drives())) {
                    charMenuTime += step;
                    if (charMenuTime > 1.0f && pilotMenu(character, world, esm, view.t)) {
                        charMenuTime = 0;
                    } else if (charMenuTime > 1.0f) {
                        std::printf("[%6.2f]   (piloto) cierra el menú del personaje\n", view.t);
                        if (uint32_t box = character.menus().container()) {  // se lo lleva todo
                            std::vector<uint32_t> forms;
                            for (const auto& s : character.inventory(box).items()) forms.push_back(s.form);
                            for (uint32_t f : forms) {
                                std::printf("[%6.2f]     coge %s\n", view.t, formName(esm, f).c_str());
                                character.transfer(box, f, -1, true);
                            }
                        }
                        character.closeMenu();
                        charMenuTime = 0;
                    }
                }
            }
            if (!stay) {
                if (outside()) {
                    world.combatHooks().autoFights = true;
                    pilot.tick(view.t, step);
                } else autopilot();
            }
            if (world.menuOpen() && !vr) {
                menuTime += step;
                if (menuTime > 1.0f) {
                    const MessageBox& m = world.menu();
                    int b = female && m.kind == MessageBox::kMessage && m.buttons.size() == 2 ? 1 : 0;
                    // El mismo mensaje una y otra vez (el menú de "revisar el personaje" al salir): el último botón
                    if (m.kind == MessageBox::kMessage && ++msgSeen[m.title + "|" + m.text] > 2)
                        b = int(m.buttons.size()) - 1;
                    if (m.kind == MessageBox::kDialogue || m.kind == MessageBox::kTerminal) {
                        b = int(m.buttons.size()) - 1;
                        for (size_t i = 0; i < m.buttons.size(); ++i)
                            if (!chosen.count(m.title + "|" + m.buttons[i])) {
                                b = int(i);
                                break;
                            }
                        chosen.insert(m.title + "|" + m.buttons[size_t(b)]);
                    }
                    if (answer >= 0 && m.kind == MessageBox::kDialogue) b = std::min(answer, int(m.buttons.size()) - 1);
                    if (outside()) b = pilot.chooseButton(m);
                    world.pressButton(b);
                    menuTime = 0;
                }
            }
            for (const char* n : {"CG01", "CG02", "CG03", "CG04"}) {
                const Quest* q = db.questByEdid(n);
                if (q && !announced.count(q->formId) && world.quests().stageDone(q->formId, 0)) {
                    announced.insert(q->formId);
                    std::printf("[%6.2f] ya se ha hecho SetStage %s 0\n", view.t, n);
                }
            }
            if (saveAt >= 0 && view.t >= saveAt && world.canSave()) {
                std::vector<uint8_t> bytes = world.saveGame();
                FILE* f = std::fopen(saveTo.c_str(), "wb");
                bool ok = f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
                if (f) std::fclose(f);
                std::printf("[%6.2f] partida guardada en %s: %zu bytes%s\n", view.t, saveTo.c_str(), bytes.size(), ok ? "" : " (ERROR)");
                saveAt = -1;
            }
            if (saveEvery > 0 && view.t >= nextCheck && world.canSave()) {
                // Ida y vuelta: guardar, cargar y volver a guardar tiene que dar los mismos bytes (menos la fecha de
                // la cabecera), y la partida sigue desde lo cargado
                nextCheck = view.t + saveEvery;
                std::vector<uint8_t> a = world.saveGame();
                std::string why;
                bool ok = world.loadGame(a, &why);
                std::vector<uint8_t> b = world.saveGame();
                std::vector<SaveSection> sa, sb;
                unpackSave(a, sa);
                unpackSave(b, sb);
                ok = ok && sa.size() == sb.size();
                for (size_t i = 0; ok && i < sa.size(); ++i)
                    if (sa[i].tag != fourcc("HEAD") &&
                        (sa[i].size != sb[i].size || std::memcmp(sa[i].data, sb[i].data, sa[i].size)))
                        ok = false, why = "distinta la sección " + fourccStr(sa[i].tag);
                ++roundTrips;
                badTrips += !ok;
                std::printf("[%6.2f] guardar y cargar: %zu bytes, %s\n", view.t, a.size(), ok ? "igual" : why.c_str());
            }
            if (goal && world.quests().stageDone(goal->formId, 0)) break;
        }
        {
            float me[3];
            world.refPos(QuestRuntime::kPlayerRef, me);
            std::printf("jugador en (%.0f, %.0f, %.0f)", me[0], me[1], me[2]);
            for (uint32_t tr : world.triggers())
                if (world.playerInside(tr)) std::printf(", dentro de %s", formName(esm, tr).c_str());
            std::printf("\n");
        }
        if (stage && !vr) stage->report();
        if (stage) stage->reportCrowd();
        if (vr && db.questByEdid("CG04") && world.quests().stageDone(db.questByEdid("CG04")->formId, 0)) vr->checkSkills();
        if (vr) std::printf("jugador: %s, %d fallos\n", vr->done() ? "todos los pasos" : "SIN ACABAR los pasos", vr->failures());
        std::printf("al cabo de %.1f s:", view.t);
        for (const char* n : {"CG00", "CG01", "CG02", "CG03", "CG04", "CGTutorial"})
            if (const Quest* q = db.questByEdid(n))
                std::printf(" %s etapa %d%s", n, world.quests().getStage(q->formId),
                            world.quests().running(q->formId) ? " (activa)" : "");
        std::printf("\nfrases %d (con voz %d, sin fichero de voz %d), jugador %s\n", view.lines, view.voiced,
                    view.missing, world.playerFemale() ? "mujer" : "hombre");
        if (plugs) {

            std::printf("personaje: nivel %d, salud %.0f, inventario %zu objetos; cara: %s\n",
                        character.level(CharacterSystem::kPlayerRef), character.getAV(CharacterSystem::kPlayerRef, 16),
                        character.playerInventory().items().size(), [&] {
                            ActorLook l;
                            return FaceState::get().playerLook(l) ? describeLook(esm, l) : std::string("la del ESM");
                        }().c_str());
        }
        if (plugs && pipboy) {
            // Las páginas del Pip-Boy como las verían las gafas: cuántas líneas, cuáles marcadas, qué pone el mapa
            CharacterMenus& m = character.menus();
            if (m.open()) character.closeMenu();
            auto show = [&](const char* what) {
                MenuScreen s = m.screen();
                int marked = 0, dim = 0, dots[6] = {0, 0, 0, 0, 0, 0};
                for (const MenuLine& l : s.lines) marked += l.mark, dim += l.dim;
                for (const MapDot& d : s.map) if (d.kind >= 0 && d.kind < 6) ++dots[d.kind];
                std::printf("pipboy %-16s pestaña %d/%d: %zu líneas (%d marcadas, %d apagadas), %zu de información, mapa %d+%d sitios, %d objetivos\n",
                            what, s.tab, s.subtab, s.lines.size(), marked, dim, s.info.size(), dots[0] + dots[2], dots[1], dots[4]);
                for (size_t i = 0; i < s.lines.size() && i < 8; ++i)
                    std::printf("    %c%c %.40s %s\n", int(i) == s.selected ? '>' : ' ', s.lines[i].mark ? '*' : ' ',
                                s.lines[i].text.c_str(), s.lines[i].value.c_str());
            };
            m.openPipBoy();
            for (int i = 0; i < 4; ++i) m.input(MenuInput::Right);
            show("STATS/GENERAL");
            m.input(MenuInput::NextTab);
            m.input(MenuInput::NextTab);
            show("DATA/LOCAL");
            m.input(MenuInput::Right);
            show("DATA/MUNDIAL");
            m.input(MenuInput::Right);
            show("DATA/MISIONES");
            m.input(MenuInput::Down);
            m.input(MenuInput::Accept);
            show("(sigue otra)");
            std::printf("    activa %s, %zu destinos con sitio\n",
                        m.activeQuest() ? esm.editorId(*esm.byFormId(m.activeQuest())).c_str() : "-", m.questMarkers().size());
            m.input(MenuInput::Right);
            show("DATA/NOTAS");
            m.input(MenuInput::Right);
            show("DATA/RADIO");
            character.closeMenu();
        }
        if (!follow.empty()) pilot.summary();
        if (roundTrips) std::printf("guardar y cargar: %d veces, %d mal\n", roundTrips, badTrips);
        std::printf("guardados automáticos: %d; reloj: día %.2f, %05.2f h\n", view.autosaves, world.daysPassed(), world.hour());
        std::printf("aún sin hacer: ");
        printCounts(world.unsupported());
        if (maxRepeats > 0) {
            int bad = 0;
            for (const auto& [who, infos] : view.said)
                for (const auto& [info, n] : infos)
                    if (n > maxRepeats) {
                        std::printf("REPITE: %s dice %d veces la INFO %08X\n", world.editorId(who).c_str(), n, info);
                        ++bad;
                    }
            std::printf("frases repetidas más de %d veces: %d\n", maxRepeats, bad);
            return bad ? 1 : 0;
        }
        return vr && vr->failures() ? 1 : 0;
    }

    if (cmd == "info") {
        // Una INFO por formID: misión, tema y condiciones
        if (argc < 4) return 2;
        uint32_t id = uint32_t(std::strtoul(argv[3], nullptr, 16));
        auto it = db.infos.find(id);
        if (it == db.infos.end()) { std::fprintf(stderr, "no hay INFO %08X\n", id); return 1; }
        const DialogInfo& in = it->second;
        std::printf("INFO %08X misión %s tema %s banderas %04X\n", id, formName(esm, in.quest).c_str(),
                    formName(esm, in.topic).c_str(), in.flags);
        for (const Condition& c : in.conditions)
            std::printf("  si %s (función %u, sobre %u)\n", condText(esm, db, c).c_str(), c.function, c.runOn);
        return 0;
    }

    if (cmd == "condiciones") {
        if (argc < 4) return 2;
        const std::string want = "," + lower(argv[3]) + ",";
        auto show = [&](const std::string& where, const std::vector<Condition>& cs) {
            std::string hits;
            for (const Condition& c : cs) {
                const char* n = opcodeName(uint16_t(c.function + 0x1000));
                if (n && want.find("," + lower(n) + ",") != std::string::npos) hits += " [" + condText(esm, db, c) + ", sobre " + std::to_string(c.runOn) + "]";
            }
            if (!hits.empty()) std::printf("%s%s\n", where.c_str(), hits.c_str());
        };
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type == fourcc("INFO") || !esm.subRecords(r, subs, scratch)) continue;
            std::vector<Condition> cs;
            Condition c;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("CTDA") && readCondition(s, c)) cs.push_back(c);
            show(fourccStr(r.type) + " " + formName(esm, r.formId), cs);
        }
        for (const auto& [id, in] : db.infos)
            show("INFO " + formName(esm, id) + " de " + formName(esm, in.quest) + " tema " + formName(esm, in.topic), in.conditions);
        return 0;
    }

    if (cmd == "pack") {
        if (argc < 4) return 2;
        std::string filt = lower(argv[3]);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if ((r.type == fourcc("NPC_") || r.type == fourcc("CREA")) && lower(esm.editorId(r)) == filt &&
                esm.subRecords(r, subs, scratch)) {
                std::printf("%s: paquetes", esm.editorId(r).c_str());
                for (const SubRecord& sr : subs)
                    if (sr.type == fourcc("PKID") && sr.size >= 4) {
                        uint32_t v;
                        std::memcpy(&v, sr.data, 4);
                        std::printf(" %s", formName(esm, v).c_str());
                    }
                std::printf("\n");
            }
            if (r.type != fourcc("PACK")) continue;
            std::string e = esm.editorId(r);
            if (lower(e).find(filt) == std::string::npos || !esm.subRecords(r, subs, scratch)) continue;
            std::printf("%s %08X:", e.c_str(), r.formId);
            int ctda = 0;
            for (const SubRecord& sr : subs) {
                uint32_t a = sr.size >= 4 ? uint32_t(sr.data[0] | sr.data[1] << 8 | sr.data[2] << 16 | uint32_t(sr.data[3]) << 24) : 0;
                auto u32 = [&](size_t o) { return sr.size >= o + 4 ? uint32_t(sr.data[o] | sr.data[o + 1] << 8 | sr.data[o + 2] << 16 | uint32_t(sr.data[o + 3]) << 24) : 0u; };
                if (sr.type == fourcc("PKDT") && sr.size >= 5) std::printf(" tipo %d banderas %08X", sr.data[4], a);
                else if (sr.type == fourcc("PLDT")) std::printf(" sitio %d %s r=%d", int(a), formName(esm, u32(4)).c_str(), int(u32(8)));
                else if (sr.type == fourcc("PLD2")) std::printf(" sitio2 %d %s", int(a), formName(esm, u32(4)).c_str());
                else if (sr.type == fourcc("PTDT")) std::printf(" objetivo %d %s n=%d", int(a), formName(esm, u32(4)).c_str(), int(u32(8)));
                else if (sr.type == fourcc("PSDT") && sr.size >= 8) std::printf(" horario mes%d dia%d hora%d dur%d", int8_t(sr.data[0]), int8_t(sr.data[1]), int8_t(sr.data[2]), int(u32(4)));
                else if (sr.type == fourcc("PKDD") && sr.size >= 8) std::printf(" diálogo tema %s", formName(esm, u32(4)).c_str());
                else if (sr.type == fourcc("PKW3") || sr.type == fourcc("PKFD") || sr.type == fourcc("PKPT") || sr.type == fourcc("PKED") || sr.type == fourcc("PUID") || sr.type == fourcc("IDLA") || sr.type == fourcc("PKE2"))
                    std::printf(" %s(%u)", fourccStr(sr.type).c_str(), sr.size);
                else if (sr.type == fourcc("CTDA")) {
                    ++ctda;
                    Condition c;
                    if (readCondition(sr, c)) std::printf(" [si %s]", condText(esm, db, c).c_str());
                }
                else if (sr.type == fourcc("POBA") || sr.type == fourcc("POEA") || sr.type == fourcc("POCA")) std::printf(" %s", fourccStr(sr.type).c_str());
                else if (sr.type == fourcc("INAM") && sr.size >= 4 && a) std::printf(" INAM %s", formName(esm, a).c_str());
                else if (sr.type == fourcc("TNAM") && sr.size >= 4 && a) std::printf(" TNAM %s", formName(esm, a).c_str());
            }
            std::printf(" condiciones %d\n", ctda);
            // Guiones del principio, del final y del cambio
            const char* what = nullptr;
            for (size_t i = 0; i < subs.size(); ++i) {
                const SubRecord& sr = subs[i];
                if (sr.type == fourcc("POBA")) what = "al empezar";
                else if (sr.type == fourcc("POEA")) what = "al acabar";
                else if (sr.type == fourcc("POCA")) what = "al cambiar";
                else if (sr.type == fourcc("SCHR") && what) {
                    ScriptCode sc;
                    readScriptSubs(subs, i, sc);
                    if (!sc.empty()) {
                        std::printf("    %s:\n", what);
                        printScript(esm, sc, "      ", false);
                    }
                    what = nullptr;
                }
            }
        }
        return 0;
    }

    if (cmd == "refs") {
        // Referencias de una celda (las de las misiones: marcadores, disparadores, puertas...)
        if (argc < 4) return 2;
        const Record* cell = esm.byEditorId(argv[3]);
        if (!cell || cell->type != fourcc("CELL")) { std::fprintf(stderr, "no hay celda %s\n", argv[3]); return 1; }
        std::string filt = argc > 4 ? lower(argv[4]) : "";
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record* r : esm.cellChildren(*cell)) {
            if (r->type != fourcc("REFR") && r->type != fourcc("ACHR") && r->type != fourcc("ACRE")) continue;
            if (!esm.subRecords(*r, subs, scratch)) continue;
            uint32_t base = 0;
            float pos[6] = {0, 0, 0, 0, 0, 0}, prim[3] = {0, 0, 0}, scale = 1;
            bool hasPrim = false;
            for (const SubRecord& sr : subs) {
                if (sr.type == fourcc("NAME") && sr.size >= 4) std::memcpy(&base, sr.data, 4);
                else if (sr.type == fourcc("DATA") && sr.size >= 24) std::memcpy(pos, sr.data, 24);
                else if (sr.type == fourcc("XPRM") && sr.size >= 12) std::memcpy(prim, sr.data, 12), hasPrim = true;
                else if (sr.type == fourcc("XSCL") && sr.size >= 4) std::memcpy(&scale, sr.data, 4);
            }
            std::string line = formName(esm, r->formId) + " " + formName(esm, base);
            if (!filt.empty() && lower(line).find(filt) == std::string::npos) continue;
            const Record* b = esm.byFormId(base);
            std::printf("%s %-28s %s %-28s (%.0f, %.0f, %.0f) giro %.0f", fourccStr(r->type).c_str(),
                        formName(esm, r->formId).c_str(), b ? fourccStr(b->type).c_str() : "?",
                        formName(esm, base).c_str(), pos[0], pos[1], pos[2], pos[5] * 57.2958f);
            if (hasPrim) std::printf(" caja %.0f x %.0f x %.0f", prim[0], prim[1], prim[2]);
            if (scale != 1) std::printf(" escala %.2f", scale);
            std::printf("%s\n", initiallyEnabled(esm, *r) ? "" : " [desactivada]");
        }
        return 0;
    }

    if (cmd == "vmcheck") {
        // Todos los guiones en seco: cada bloque de cada guion, y los de etapas y diálogos enteros
        PrintWorld world(esm, true);
        QuestRuntime rt(esm, db, &world);
        size_t n = 0, bad = 0;
        std::map<std::string, int> errors;
        forEachScript(esm, db, [&](const ScriptCode& sc, const std::string& where) {
            ++n;
            ScriptLocals locals;
            std::string err;
            bool ok = true;
            for (uint16_t bt = 0; bt < 40 && ok; ++bt) {
                if (!hasBlock(sc, bt)) continue;
                ok = runScript(sc, locals, 0, rt, bt, &err);
            }
            if (ok && sc.code.size() && !hasBlock(sc, 0) && !hasBlock(sc, 1) && !hasBlock(sc, 2))
                ok = runScript(sc, locals, 0, rt, 0xFFFF, &err);
            if (!ok) {
                ++bad;
                if (errors[err]++ < 3) std::printf("%s: %s\n", where.c_str(), err.c_str());
            }
        });
        std::printf("%zu guiones ejecutados en seco, %zu con errores\n", n, bad);
        for (const auto& [e, k] : errors) std::printf("  %5d  %s\n", k, e.c_str());
        printCounts(world.counts);
        return 0;
    }

    if (cmd == "quests") {
        std::string filt = argc > 3 ? lower(argv[3]) : "";
        std::vector<const Quest*> v;
        for (const auto& [id, q] : db.quests)
            if (filt.empty() || lower(q.edid).find(filt) != std::string::npos || lower(q.name).find(filt) != std::string::npos)
                v.push_back(&q);
        std::sort(v.begin(), v.end(), [](const Quest* a, const Quest* b) { return a->edid < b->edid; });
        for (const Quest* q : v) {
            size_t infos = db.infosByQuest.count(q->formId) ? db.infosByQuest.at(q->formId).size() : 0;
            std::printf("%08X %-24s %-36s etapas %3zu objetivos %2zu INFO %4zu%s guion %s\n", q->formId, q->edid.c_str(),
                        q->name.c_str(), q->stages.size(), q->objectives.size(), infos,
                        (q->flags & 1) ? " [al empezar]" : "", formName(esm, q->script).c_str());
        }
        return 0;
    }

    if (cmd == "quest") {
        if (argc < 4) return 2;
        const Quest* q = db.questByEdid(argv[3]);
        if (!q) { std::fprintf(stderr, "no está la misión %s\n", argv[3]); return 1; }
        bool src = argc > 4 && std::string(argv[4]) == "fuente";
        std::printf("== %s %08X \"%s\" flags=%02X prioridad=%u retardo=%g guion=%s\n", q->edid.c_str(), q->formId,
                    q->name.c_str(), q->flags, q->priority, q->delay, formName(esm, q->script).c_str());
        for (const Condition& c : q->conditions) std::printf("  condición: %s\n", condText(esm, db, c).c_str());
        for (const QuestStage& st : q->stages) {
            std::printf("  etapa %u\n", st.index);
            for (const QuestLogEntry& e : st.entries) {
                if (e.flags) std::printf("    flags %02X%s%s\n", e.flags, (e.flags & 1) ? " completa" : "", (e.flags & 2) ? " falla" : "");
                for (const Condition& c : e.conditions) std::printf("    si %s\n", condText(esm, db, c).c_str());
                if (!e.logText.empty()) std::printf("    diario: %zu caracteres\n", e.logText.size());
                if (!e.script.empty()) printScript(esm, e.script, "      ", src);
                if (e.nextQuest) std::printf("    siguiente misión %s\n", formName(esm, e.nextQuest).c_str());
            }
        }
        for (const QuestObjective& o : q->objectives) {
            std::printf("  objetivo %d: %s\n", o.index, o.text.c_str());
            for (const QuestTarget& t : o.targets) {
                std::printf("    destino %s\n", formName(esm, t.ref).c_str());
                for (const Condition& c : t.conditions) std::printf("      si %s\n", condText(esm, db, c).c_str());
            }
        }
        if (q->script) {
            const Record* r = esm.byFormId(q->script);
            ScriptCode sc;
            if (r && loadScript(esm, *r, sc)) {
                std::printf("  guion de misión %s (%zu bytes, %zu variables)\n", sc.edid.c_str(), sc.code.size(), sc.vars.size());
                printScript(esm, sc, "    ", src);
            }
        }
        return 0;
    }

    if (cmd == "script") {
        if (argc < 4) return 2;
        const Record* r = esm.byEditorId(argv[3]);
        if (!r) r = esm.byFormId(uint32_t(std::strtoul(argv[3], nullptr, 16)));
        if (!r || r->type != fourcc("SCPT")) { std::fprintf(stderr, "no hay SCPT %s\n", argv[3]); return 1; }
        ScriptCode sc;
        loadScript(esm, *r, sc);
        std::printf("== %s %08X tipo %u, %zu bytes, %zu variables, %zu referencias\n", sc.edid.c_str(), sc.formId,
                    sc.type, sc.code.size(), sc.vars.size(), sc.refs.size());
        for (const ScriptVar& v : sc.vars) std::printf("  var %u %s %s\n", v.index, v.isInt ? "int" : "float", v.name.c_str());
        printScript(esm, sc, "  ", argc > 4 && std::string(argv[4]) == "fuente");
        return 0;
    }

    if (cmd == "dialog") {
        if (argc < 4) return 2;
        const Quest* q = db.questByEdid(argv[3]);
        if (!q) { std::fprintf(stderr, "no está la misión %s\n", argv[3]); return 1; }
        int maxInfos = argc > 4 ? std::atoi(argv[4]) : 1000000;
        std::map<uint32_t, std::vector<const DialogInfo*>> byTopic;
        if (db.infosByQuest.count(q->formId))
            for (uint32_t id : db.infosByQuest.at(q->formId)) byTopic[db.infos.at(id).topic].push_back(&db.infos.at(id));
        int shown = 0;
        for (auto& [tid, list] : byTopic) {
            auto t = db.topics.find(tid);
            std::printf("tema %s [%s] \"%s\": %zu INFO\n", formName(esm, tid).c_str(),
                        t != db.topics.end() ? topicTypeName(t->second.type) : "?",
                        t != db.topics.end() ? t->second.name.c_str() : "", list.size());
            for (const DialogInfo* d : list) {
                if (shown++ >= maxInfos) continue;
                std::printf("  INFO %08X flags=%04X anterior=%08X respuestas=%zu", d->formId, d->flags, d->prevInfo, d->responses.size());
                if (d->speaker) std::printf(" habla=%s", formName(esm, d->speaker).c_str());
                std::printf("\n");
                for (const Condition& c : d->conditions) std::printf("    si %s\n", condText(esm, db, c).c_str());
                for (const Response& r : d->responses)
                    std::printf("    %u: (%zu caracteres, emoción %u %d)\n", r.number, r.text.size(), r.emotionType, r.emotionValue);
                for (uint32_t c : d->choices) std::printf("    opción -> %s\n", formName(esm, c).c_str());
                for (uint32_t c : d->addTopics) std::printf("    añade tema %s\n", formName(esm, c).c_str());
                if (!d->beginScript.empty()) { std::printf("    al empezar:\n"); printScript(esm, d->beginScript, "      ", false); }
                if (!d->endScript.empty()) { std::printf("    al acabar:\n"); printScript(esm, d->endScript, "      ", false); }
            }
        }
        return 0;
    }

    if (cmd == "opderive") return opderive(esm, db);

    if (cmd == "usos") {
        if (argc < 4) return 2;
        for (int a = 3; a < argc; ++a) {
            const Record* t = esm.byEditorId(argv[a]);
            if (!t) t = esm.byFormId(uint32_t(std::strtoul(argv[a], nullptr, 16)));
            if (!t) { std::printf("%s: no está\n", argv[a]); continue; }
            uint32_t id = t->formId;
            std::printf("== %s %s %08X", esm.editorId(*t).c_str(), fourccStr(t->type).c_str(), id);
            if (const Record* c = esm.cellOf(*t)) std::printf(" en la celda %s", formName(esm, c->formId).c_str());
            std::printf("\n");
            forEachScript(esm, db, [&](const ScriptCode& sc, const std::string& where) {
                for (const ScriptRef& r : sc.refs)
                    if (!r.isLocal && r.id == id) { std::printf("  guion %s\n", where.c_str()); break; }
            });
            // Registros (no guiones) que llevan el formID en algún subregistro de 4 bytes
            int n = 0;
            for (const Record& r : esm.records()) {
                if (r.type == fourcc("SCPT") || r.type == fourcc("REFR") || r.type == fourcc("NAVM")) continue;
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (!esm.subRecords(r, subs, scratch)) continue;
                for (const SubRecord& s : subs)
                    if (s.size == 4 && rd32(s.data) == id && !isScriptSub(s.type)) {
                        if (n++ < 40) std::printf("  %s %s (%s)\n", fourccStr(r.type).c_str(), formName(esm, r.formId).c_str(), fourccStr(s.type).c_str());
                        break;
                    }
            }
        }
        return 0;
    }

    if (cmd == "opall" && argc >= 4) {
        // f3info opall <esm> Funcion: todos los guiones que la llaman
        forEachScript(esm, db, [&](const ScriptCode& sc, const std::string& where) {
            bool found = false;
            forEachCall(sc.code, [&](const CallSite& c) { found |= funcLabel(c.op) == argv[3]; });
            if (found) std::printf("%s\n", where.c_str());
        });
        return 0;
    }
    if (cmd == "opall") {
        // Todas las funciones que llaman los guiones del ESM (no las condiciones), con cuántos guiones las usan
        std::map<std::string, std::pair<int, std::string>> use;
        forEachScript(esm, db, [&](const ScriptCode& sc, const std::string& where) {
            std::set<std::string> here;
            forEachCall(sc.code, [&](const CallSite& c) { here.insert(funcLabel(c.op)); });
            for (const std::string& n : here) {
                auto& u = use[n];
                if (u.first++ == 0) u.second = where;
            }
        });
        for (auto& [n, u] : use) std::printf("%s\t%d\t%s\n", n.c_str(), u.first, u.second.c_str());
        return 0;
    }
    if (cmd == "scriptcheck") {
        int total = 0, bad = 0, unknownFunc = 0;
        std::map<uint16_t, int> unknown;
        forEachScript(esm, db, [&](const ScriptCode& sc, const std::string& where) {
            ++total;
            std::string e;
            if (!forEachCall(sc.code, [&](const CallSite& c) {
                    if (!opcodeName(c.op) && unknown[c.op]++ == 0) std::printf("  %04X sin nombre, p. ej. en %s\n", c.op, where.c_str());
                }, &e)) {
                if (++bad <= 10) std::printf("  %s: %s\n", where.c_str(), e.c_str());
            }
        });
        for (auto& [op, n] : unknown) unknownFunc += n;
        std::printf("%d guiones, %d con bytecode que no se entiende, %zu opcodes sin nombre (%d usos)\n", total, bad,
                    unknown.size(), unknownFunc);
        return 0;
    }

    if (cmd == "opcount") {
        FuncInventory inv;
        std::string cellPrefix;
        std::vector<std::string> qs;
        for (int a = 3; a < argc; ++a) {
            if (std::string(argv[a]) == "--celdas" && a + 1 < argc) cellPrefix = lower(argv[++a]);
            else qs.push_back(argv[a]);
        }
        int infos = 0, stages = 0, responses = 0;
        for (const std::string& name : qs) {
            const Quest* q = db.questByEdid(name);
            if (!q) { std::fprintf(stderr, "no está la misión %s\n", name.c_str()); continue; }
            inv.add(q->conditions);
            for (const QuestStage& st : q->stages) {
                ++stages;
                for (const QuestLogEntry& e : st.entries) { inv.add(e.script); inv.add(e.conditions); }
            }
            for (const QuestObjective& o : q->objectives)
                for (const QuestTarget& t : o.targets) inv.add(t.conditions);
            static std::vector<ScriptCode> keep;
            keep.reserve(4096);
            if (q->script) {
                const Record* r = esm.byFormId(q->script);
                keep.emplace_back();
                if (r) loadScript(esm, *r, keep.back());
                inv.add(keep.back());
            }
            if (db.infosByQuest.count(q->formId))
                for (uint32_t id : db.infosByQuest.at(q->formId)) {
                    const DialogInfo& d = db.infos.at(id);
                    ++infos;
                    responses += int(d.responses.size());
                    inv.add(d.conditions);
                    inv.add(d.beginScript);
                    inv.add(d.endScript);
                }
        }
        int objScripts = 0, cells = 0;
        static std::vector<ScriptCode> objs;
        if (!cellPrefix.empty()) {
            std::set<uint32_t> scr;
            for (const Record& c : esm.records()) {
                if (c.type != fourcc("CELL") || esm.inWorldspace(c)) continue;
                if (lower(esm.editorId(c)).rfind(cellPrefix, 0) != 0) continue;
                ++cells;
                for (const Record* ch : esm.cellChildren(c)) {
                    if (ch->type != fourcc("REFR") && ch->type != fourcc("ACHR") && ch->type != fourcc("ACRE")) continue;
                    std::vector<SubRecord> subs;
                    std::vector<uint8_t> scratch;
                    if (!esm.subRecords(*ch, subs, scratch)) continue;
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("NAME") && s.size >= 4) {
                            uint32_t sid = scriptOfBase(esm, rd32(s.data));
                            if (sid) scr.insert(sid);
                        }
                }
            }
            objs.reserve(scr.size());
            for (uint32_t sid : scr) {
                const Record* r = esm.byFormId(sid);
                if (!r) continue;
                objs.emplace_back();
                if (loadScript(esm, *r, objs.back())) { inv.add(objs.back()); ++objScripts; }
            }
        }
        std::printf("misiones %zu, etapas %d, INFO %d, frases %d, celdas %d, guiones de objeto %d\n", qs.size(), stages,
                    infos, responses, cells, objScripts);
        std::printf("guiones %d (%d bytes), %d sin entender\n", inv.scripts, inv.bytes, inv.failed);
        std::vector<std::pair<int, uint16_t>> v;
        std::map<uint16_t, int> all;
        for (auto& [op, n] : inv.calls) all[op] += n;
        for (auto& [op, n] : inv.conditions) all[op] += n;
        for (auto& [op, n] : all) v.push_back({n, op});
        std::sort(v.rbegin(), v.rend());
        std::printf("%zu funciones distintas (%zu en guiones, %zu en condiciones)\n", all.size(), inv.calls.size(),
                    inv.conditions.size());
        for (auto& [n, op] : v)
            std::printf("  %04X %-32s %5d  (guion %d, condición %d)\n", op, funcLabel(op).c_str(), n,
                        inv.calls.count(op) ? inv.calls[op] : 0, inv.conditions.count(op) ? inv.conditions[op] : 0);
        std::printf("bloques:\n");
        for (auto& [b, n] : inv.blocks) std::printf("  %-24s %d\n", blockTypeName(b), n);
        return 0;
    }
    return -1;
}
