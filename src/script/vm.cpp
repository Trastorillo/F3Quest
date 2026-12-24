// Intérprete del bytecode de los guiones (formato en bytecode.h). Recorre las sentencias de arriba abajo con una
// pila de if/elseif/else/endif; los saltos que guarda el bytecode no se usan (se busca el endif emparejado).
#include "script/vm.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "script/bytecode.h"
#include "script/opcodes.h"

namespace f3 {
namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

void setErr(std::string* e, const std::string& m) {
    if (e && e->empty()) *e = m;
}

bool isOpChar(uint8_t c) { return c && std::strchr("=!<>&|+-*/~()", c) != nullptr; }

// Formulario al que apunta la referencia idx (1..n) del guion: SCRO, o una variable local que guarda una ref
uint32_t resolveRef(const ScriptCode& sc, uint16_t idx, const ScriptLocals& locals) {
    if (idx == 0 || idx > sc.refs.size()) return 0;
    const ScriptRef& r = sc.refs[idx - 1];
    if (r.isLocal) return uint32_t(locals.get(r.id));
    return r.id;
}

// Funciones cuyo primer parámetro es un código de 16 bits sin etiqueta (valor de actor, sexo, grupo de animación)
bool firstParamIsCode(uint16_t op) {
    static const uint16_t codes[] = {
        opcodeByName("GetAV"), opcodeByName("SetAV"), opcodeByName("ModAV"), opcodeByName("RestoreAV"),
        opcodeByName("ForceAV"), opcodeByName("GetBaseAV"), opcodeByName("GetPermanentAV"), opcodeByName("DamageAV"),
        opcodeByName("SetPlayerTagSkill"), opcodeByName("SexChange"), opcodeByName("PlayGroup"),
        opcodeByName("LoopGroup"), opcodeByName("PickIdle"), opcodeByName("GetActorValue"),
        opcodeByName("GetPermanentActorValue"), opcodeByName("IsAnimPlaying")};
    for (uint16_t c : codes)
        if (c && c == op) return true;
    return false;
}

bool firstParamIsString(uint16_t op) {
    static const uint16_t bink = opcodeByName("PlayBink"), gs = opcodeByName("GetGameSetting");
    return (bink && op == bink) || (gs && op == gs);
}

// Funciones cuyo primer parámetro es una referencia: en una condición, si viene vacía, es "el otro"
bool firstParamIsRef(uint16_t op) {
    static const uint16_t ops[] = {
        opcodeByName("GetDistance"), opcodeByName("GetDetected"), opcodeByName("GetDisposition"),
        opcodeByName("GetHeadingAngle"), opcodeByName("GetLineOfSight"), opcodeByName("GetInSameCell"),
        opcodeByName("GetIsReference"), opcodeByName("GetFriendHit"), opcodeByName("GetDetectionLevel"),
        opcodeByName("GetShouldAttack"), opcodeByName("IsCurrentFurnitureRef"), opcodeByName("IsCombatTarget"),
        opcodeByName("GetThreatRatio")};
    for (uint16_t o : ops)
        if (o && o == op) return true;
    return false;
}

// Funciones que no preguntan por nadie: misiones, globales, reloj, el jugador, el azar
bool worksWithoutRef(uint16_t op) {
    static const uint16_t ops[] = {
        opcodeByName("GetStage"), opcodeByName("GetStageDone"), opcodeByName("GetQuestRunning"),
        opcodeByName("GetQuestCompleted"), opcodeByName("GetQuestVariable"), opcodeByName("GetGlobalValue"),
        opcodeByName("GetObjectiveCompleted"), opcodeByName("GetObjectiveDisplayed"), opcodeByName("GetDeadCount"),
        opcodeByName("GetRandomPercent"), opcodeByName("GetCurrentTime"), opcodeByName("GetDayOfWeek"),
        opcodeByName("GetPCIsClass"), opcodeByName("GetPCIsRace"), opcodeByName("GetPCIsSex"),
        opcodeByName("GetPCInFaction"), opcodeByName("GetPCMiscStat"), opcodeByName("GetPCFame"),
        opcodeByName("GetPlayerTeammateCount"), opcodeByName("GetScriptVariable"), opcodeByName("GetInCell"),
        opcodeByName("IsPlayerTagSkill"), opcodeByName("IsPlayerActionActive"), opcodeByName("GetPlayerName"),
        opcodeByName("GetPCExpelled"), opcodeByName("GetPCEnemyofFaction"), opcodeByName("GetVATSMode"),
        opcodeByName("GetVATSValue"), opcodeByName("IsPlayerMovingIntoNewSpace"), opcodeByName("GetDisabled")};
    for (uint16_t o : ops)
        if (o && o == op) return true;
    return false;
}

// Funciones cuyo primer parámetro es un eje: un solo byte, 'X', 'Y' o 'Z'
bool firstParamIsAxis(uint16_t op) {
    static const uint16_t ops[] = {opcodeByName("GetPos"), opcodeByName("SetPos"), opcodeByName("GetAngle"),
                                   opcodeByName("SetAngle")};
    for (uint16_t o : ops)
        if (o && o == op) return true;
    return false;
}

class Runner {
public:
    Runner(const ScriptCode& sc, ScriptLocals& locals, uint32_t self, ScriptHost& host, std::string* err)
        : sc_(sc), locals_(locals), self_(self), host_(host), err_(err) {}

    double call(uint16_t op, uint16_t refIndex, const uint8_t* p, uint16_t len) {
        ScriptCall c;
        c.op = op;
        c.self = self_;
        c.script = &sc_;
        if (refIndex) {
            c.target = resolveRef(sc_, refIndex, locals_);
            c.explicitTarget = true;
            // Una variable ref aún vacía: no se hace sobre nadie. Antes caía en quien corre el guion, y el de Kenny
            // (DLC04FF04 50) desactivaba al jugador
            if (!c.target) return 0;
        } else {
            c.target = self_;
        }
        c.args = decodeArgs(op, p, len, sc_, locals_, host_);
        return host_.call(c);
    }

    // Expresión en notación polaca inversa
    double eval(const uint8_t* p, size_t len) {
        double st[64];
        int n = 0;
        auto push = [&](double v) {
            if (n < 64) st[n++] = v;
        };
        auto pop = [&]() { return n > 0 ? st[--n] : 0.0; };
        uint16_t pendingRef = 0;
        size_t i = 0;
        while (i < len) {
            uint8_t c = p[i];
            if (c == ' ') { ++i; continue; }
            if ((c >= '0' && c <= '9') || c == '.') {
                size_t b = i;
                while (i < len && ((p[i] >= '0' && p[i] <= '9') || p[i] == '.' || p[i] == 'e')) ++i;
                push(std::atof(std::string(reinterpret_cast<const char*>(p + b), i - b).c_str()));
                continue;
            }
            if ((c == 's' || c == 'l' || c == 'f') && i + 3 <= len) {
                uint16_t v = rd16(p + i + 1);
                if (pendingRef) push(host_.getRemoteVar(resolveRef(sc_, pendingRef, locals_), v));
                else push(locals_.get(v));
                pendingRef = 0;
                i += 3;
                continue;
            }
            if (c == 'G' && i + 3 <= len) {
                uint16_t idx = rd16(p + i + 1);
                push(idx && idx <= sc_.refs.size() ? host_.getGlobal(sc_.refs[idx - 1].id) : 0.0);
                pendingRef = 0;
                i += 3;
                continue;
            }
            if (c == 'Z' && i + 3 <= len) {
                push(double(resolveRef(sc_, rd16(p + i + 1), locals_)));
                pendingRef = 0;
                i += 3;
                continue;
            }
            if (c == 'r' && i + 3 <= len) {
                pendingRef = rd16(p + i + 1);
                i += 3;
                continue;
            }
            if (c == 'X' && i + 5 <= len) {
                uint16_t op = rd16(p + i + 1), l = rd16(p + i + 3);
                if (i + 5 + l > len) { setErr(err_, "parámetros truncados en expresión"); return 0; }
                push(call(op, pendingRef, p + i + 5, l));
                pendingRef = 0;
                i += 5 + l;
                continue;
            }
            if (isOpChar(c)) {
                char o[3] = {0, 0, 0};
                size_t k = 0;
                while (i < len && isOpChar(p[i])) {
                    if (k < 2) o[k++] = char(p[i]);
                    ++i;
                }
                pendingRef = 0;
                std::string s(o);
                if (s == "~") { push(-pop()); continue; }
                if (s == "(" || s == ")") continue;
                double b = pop(), a = pop();
                if (s == "+") push(a + b);
                else if (s == "-") push(a - b);
                else if (s == "*") push(a * b);
                else if (s == "/") push(b != 0 ? a / b : 0.0);
                else if (s == "==") push(a == b);
                else if (s == "!=") push(a != b);
                else if (s == ">") push(a > b);
                else if (s == "<") push(a < b);
                else if (s == ">=") push(a >= b);
                else if (s == "<=") push(a <= b);
                else if (s == "&&") push(a != 0 && b != 0);
                else if (s == "||") push(a != 0 || b != 0);
                else { setErr(err_, "operador desconocido " + s); return 0; }
                continue;
            }
            setErr(err_, "ficha desconocida en la expresión");
            return 0;
        }
        return n > 0 ? st[n - 1] : 0.0;
    }

    void set(const Statement& s) {
        size_t k = 0;
        uint16_t ref = 0;
        if (s.len >= 3 && s.data[0] == 'r') {
            ref = rd16(s.data + 1);
            k = 3;
        }
        if (k + 3 > s.len) { setErr(err_, "set sin destino"); return; }
        uint8_t kind = s.data[k];
        uint16_t idx = rd16(s.data + k + 1);
        k += 3;
        if (k + 2 > s.len) { setErr(err_, "set sin expresión"); return; }
        uint16_t el = rd16(s.data + k);
        k += 2;
        if (k + el > s.len) { setErr(err_, "expresión de set truncada"); return; }
        double v = eval(s.data + k, el);
        if (kind == 'G') {
            if (idx && idx <= sc_.refs.size()) host_.setGlobal(sc_.refs[idx - 1].id, v);
            return;
        }
        if (ref) {
            // También las enteras de otro guion: su clase viene en el propio bytecode
            if (kind == 's' || kind == 'l') v = std::trunc(v);
            host_.setRemoteVar(resolveRef(sc_, ref, locals_), idx, v);
            return;
        }
        // Las variables enteras guardan enteros (truncando, como el juego)
        const ScriptVar* var = sc_.var(idx);
        if (var && var->isInt && kind != 'f') v = std::trunc(v);
        locals_.v[idx] = v;
    }

    // Ejecuta las sentencias [from, to). Devuelve false si se encontró un return.
    bool run(const std::vector<Statement>& st, size_t from, size_t to) {
        struct Cond {
            bool active, taken, parentOn;
        };
        std::vector<Cond> stack;
        auto on = [&]() { return stack.empty() || (stack.back().active && stack.back().parentOn); };
        for (size_t i = from; i < to; ++i) {
            const Statement& s = st[i];
            switch (s.op) {
            case kOpIf: {
                bool parent = on();
                bool c = false;
                if (parent && s.len >= 4) c = eval(s.data + 4, rd16(s.data + 2)) != 0;
                stack.push_back({c, c || !parent, parent});
                break;
            }
            case kOpElseIf:
                // Sin if: guiones con un endif de más antes del elseif (pasa en 3 del juego). Se salta esa rama.
                if (stack.empty()) { stack.push_back({false, true, true}); break; }
                if (stack.back().taken || !stack.back().parentOn) {
                    stack.back().active = false;
                } else {
                    bool c = s.len >= 4 && eval(s.data + 4, rd16(s.data + 2)) != 0;
                    stack.back().active = c;
                    stack.back().taken = c;
                }
                break;
            case kOpElse:
                if (stack.empty()) { stack.push_back({false, true, true}); break; }
                stack.back().active = !stack.back().taken;
                stack.back().taken = true;
                break;
            case kOpEndIf:
                if (!stack.empty()) stack.pop_back();
                break;
            case kOpReturn:
                if (on()) return false;
                break;
            case kOpSet:
                if (on()) set(s);
                break;
            default:
                if (s.op >= kOpFunctionBase && on()) call(s.op, s.refIndex, s.data, s.len);
                break;  // declaraciones de variables, scriptname, etc.
            }
        }
        return true;
    }

private:
    const ScriptCode& sc_;
    ScriptLocals& locals_;
    uint32_t self_;
    ScriptHost& host_;
    std::string* err_;
};

}  // namespace

std::vector<ScriptArg> decodeArgs(uint16_t op, const uint8_t* p, uint16_t len, const ScriptCode& sc,
                                  const ScriptLocals& locals, ScriptHost& host) {
    std::vector<ScriptArg> out;
    if (len < 2 || !p) return out;
    uint16_t count = rd16(p);
    size_t i = 2;
    std::vector<size_t> remote;  // dónde hay un «Dueño.variable»
    bool counted = false;
    for (uint16_t k = 0; k < count && i < len; ++k) {
        ScriptArg a;
        if (k == 0 && firstParamIsString(op) && i + 2 <= len) {
            uint16_t l = rd16(p + i);
            if (i + 2 + l > len) break;
            a.kind = ScriptArg::kString;
            a.str.assign(reinterpret_cast<const char*>(p + i + 2), l);
            i += 2 + l;
            out.push_back(std::move(a));
            continue;
        }
        if (k == 0 && firstParamIsAxis(op)) {
            a.kind = ScriptArg::kCode;
            a.num = p[i++];
            out.push_back(std::move(a));
            continue;
        }
        if (k == 0 && firstParamIsCode(op) && i + 2 <= len) {
            a.kind = ScriptArg::kCode;
            a.num = rd16(p + i);
            i += 2;
            out.push_back(std::move(a));
            continue;
        }
        uint8_t t = p[i];
        if (!counted) remote = remoteVarArgs(p, len, i, count - k), counted = true;
        if (std::find(remote.begin(), remote.end(), i) != remote.end()) {
            a.kind = ScriptArg::kNumber;
            a.num = host.getRemoteVar(resolveRef(sc, rd16(p + i + 1), locals), rd16(p + i + 4));
            a.form = a.num > 0 ? uint32_t(a.num) : 0;  // por si guarda una referencia
            i += 6;
        } else if ((t == 'r' || t == 'G') && i + 3 <= len) {
            uint16_t idx = rd16(p + i + 1);
            a.kind = ScriptArg::kForm;
            a.form = resolveRef(sc, idx, locals);
            if (t == 'G') a.num = host.getGlobal(a.form);
            i += 3;
        } else if ((t == 's' || t == 'l' || t == 'f') && i + 3 <= len) {
            a.kind = ScriptArg::kNumber;
            a.num = locals.get(rd16(p + i + 1));
            a.form = uint32_t(a.num);  // por si la variable guarda una referencia
            i += 3;
        } else if (t == 'n' && i + 5 <= len) {
            a.num = int32_t(rd32(p + i + 1));
            i += 5;
        } else if (t == 'z' && i + 9 <= len) {
            std::memcpy(&a.num, p + i + 1, 8);
            i += 9;
        } else if (i + 2 <= len) {
            // Sin etiqueta: un código de 16 bits
            a.kind = ScriptArg::kCode;
            a.num = rd16(p + i);
            i += 2;
        } else {
            break;
        }
        out.push_back(std::move(a));
    }
    // ShowMessage: detrás van los números que rellenan el texto (u16 cuántos y cada uno con su etiqueta) y el tiempo (u32)
    static const uint16_t showMessage = opcodeByName("ShowMessage");
    if (op != showMessage || i + 2 > len) return out;
    uint16_t values = rd16(p + i);
    i += 2;
    while (values-- && i + 3 <= len) {
        ScriptArg a;
        a.kind = ScriptArg::kNumber;
        const uint8_t t = p[i];
        if (t == 'r' && i + 6 <= len) {  // Dueño.variable
            a.num = host.getRemoteVar(resolveRef(sc, rd16(p + i + 1), locals), rd16(p + i + 4));
            i += 6;
        } else if (t == 's' || t == 'l' || t == 'f') {
            a.num = locals.get(rd16(p + i + 1));
            i += 3;
        } else if (t == 'G') {
            a.num = host.getGlobal(resolveRef(sc, rd16(p + i + 1), locals));
            i += 3;
        } else if (t == 'n' && i + 5 <= len) {
            a.num = int32_t(rd32(p + i + 1));
            i += 5;
        } else if (t == 'z' && i + 9 <= len) {
            std::memcpy(&a.num, p + i + 1, 8);
            i += 9;
        } else {
            break;
        }
        out.push_back(std::move(a));
    }
    return out;
}

bool hasBlock(const ScriptCode& sc, uint16_t blockType) {
    std::vector<Statement> st;
    if (!parseStatements(sc.code, st)) return false;
    for (const Statement& s : st)
        if (s.op == kOpBegin && s.len >= 2 && rd16(s.data) == blockType) return true;
    return false;
}

bool runScript(const ScriptCode& sc, ScriptLocals& locals, uint32_t self, ScriptHost& host, uint16_t blockType,
               std::string* error) {
    std::vector<Statement> st;
    if (!parseStatements(sc.code, st, error)) return false;
    std::string err;
    Runner r(sc, locals, self, host, &err);
    bool anyBegin = false;
    for (const Statement& s : st) anyBegin |= s.op == kOpBegin;
    if (!anyBegin) {
        r.run(st, 0, st.size());
    } else {
        for (size_t i = 0; i < st.size(); ++i) {
            if (st[i].op != kOpBegin || st[i].len < 2) continue;
            size_t end = i + 1;
            while (end < st.size() && st[end].op != kOpEnd) ++end;
            uint16_t bt = rd16(st[i].data);
            std::vector<ScriptArg> params;
            if (st[i].len > 6) {
                // Parámetros del begin, con el mismo formato que los de una llamada
                params = decodeArgs(0, st[i].data + 6, uint16_t(st[i].len - 6), sc, locals, host);
            }
            if (host.blockMatches(bt, params, blockType)) {
                if (!r.run(st, i + 1, end)) break;  // return: se acaba el guion
            }
            i = end;
        }
    }
    if (!err.empty()) {
        if (error) *error = err;
        return false;
    }
    return true;
}

bool compareCondition(uint8_t op, double a, double b) {
    switch (op & 7) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return a > b;
    case 3: return a >= b;
    case 4: return a < b;
    case 5: return a <= b;
    default: return false;
    }
}

bool evalConditions(const std::vector<Condition>& cs, uint32_t subject, uint32_t target, ScriptHost& host,
                    const std::unordered_map<uint32_t, bool>* formExists) {
    (void)formExists;
    // Grupos de condiciones unidas por OR; entre grupos, AND
    bool all = true, group = false, inGroup = false;
    for (size_t i = 0; i < cs.size(); ++i) {
        const Condition& c = cs[i];
        ScriptCall call;
        call.op = uint16_t(c.function + kOpFunctionBase);
        call.self = subject;
        // Sobre quién se mira y quién es "el otro", que ocupa el sitio de un parámetro de referencia vacío
        uint32_t other = target;
        call.target = subject;
        if (c.runOn == 1) call.target = target, other = subject;
        else if (c.runOn == 2) call.target = c.reference;
        else if (c.runOn == 3) call.target = host.conditionRef(3, subject), other = subject;
        else if (c.runOn == 4) call.target = host.conditionRef(4, subject), other = 0;
        call.explicitTarget = c.runOn != 0;
        const uint32_t p1 = !c.param1 && firstParamIsRef(call.op) ? other : c.param1;
        for (uint32_t p : {p1, c.param2}) {
            ScriptArg a;
            a.kind = ScriptArg::kForm;
            a.form = p;
            a.num = double(p);
            call.args.push_back(a);
        }
        // Si no hay sobre quién mirarla (nadie con quien pelee, sin enlazar), no se cumple, compare lo que compare
        const bool missing = !call.target && !worksWithoutRef(call.op);
        const double v = missing ? 0.0 : host.call(call);
        const double ref = (c.flags & 0x04) ? host.getGlobal(c.global) : double(c.value);
        const bool ok = !missing && compareCondition(c.op, float(v), float(ref));
        group = inGroup ? (group || ok) : ok;
        inGroup = true;
        if (!(c.flags & 0x01)) {  // fin del grupo OR
            all = all && group;
            inGroup = false;
        }
    }
    if (inGroup) all = all && group;
    return all;
}

}  // namespace f3
