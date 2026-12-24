#include "script/bytecode.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace f3 {
namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

void setErr(std::string* e, const std::string& m) {
    if (e) *e = m;
}

bool isOpChar(uint8_t c) { return c && std::strchr("=!<>&|+-*/~()", c) != nullptr; }

std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    char b[4];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof b, "%02x", p[i]);
        if (i) s += ' ';
        s += b;
    }
    return s;
}

// Recorre una expresión en notación polaca inversa; llama a onCall por cada 'X'.
bool walkExpression(const uint8_t* p, size_t len, uint16_t pendingRef,
                    const std::function<void(const CallSite&)>& onCall, std::string* err) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = p[i];
        if (c == ' ') { ++i; continue; }
        if ((c >= '0' && c <= '9') || c == '.') {
            while (i < len && ((p[i] >= '0' && p[i] <= '9') || p[i] == '.' || p[i] == 'e')) ++i;
            continue;
        }
        if (c == 's' || c == 'l' || c == 'f' || c == 'G' || c == 'Z') {
            if (i + 3 > len) { setErr(err, "variable truncada"); return false; }
            i += 3;
            pendingRef = 0;
            continue;
        }
        if (c == 'r') {
            if (i + 3 > len) { setErr(err, "referencia truncada"); return false; }
            pendingRef = rd16(p + i + 1);
            i += 3;
            continue;
        }
        if (c == 'X') {
            if (i + 5 > len) { setErr(err, "función truncada en expresión"); return false; }
            uint16_t op = rd16(p + i + 1), l = rd16(p + i + 3);
            if (i + 5 + l > len) { setErr(err, "parámetros truncados en expresión"); return false; }
            onCall({op, pendingRef, p + i + 5, l, true});
            pendingRef = 0;
            i += 5 + l;
            continue;
        }
        if (isOpChar(c)) {
            while (i < len && isOpChar(p[i])) ++i;
            pendingRef = 0;
            continue;
        }
        char b[64];
        std::snprintf(b, sizeof b, "ficha desconocida 0x%02x en la expresión", c);
        setErr(err, b);
        return false;
    }
    return true;
}

}  // namespace

std::vector<size_t> remoteVarArgs(const uint8_t* p, size_t len, size_t from, size_t count) {
    std::vector<size_t> pairs;
    size_t pieces = 0;
    bool ref = false;  // la pieza de antes es una referencia
    for (size_t i = from; i < len; ++pieces) {
        const uint8_t t = p[i];
        const bool var = t == 's' || t == 'l' || t == 'f';
        const size_t n = var || t == 'r' || t == 'G' ? 3 : t == 'n' ? 5 : t == 'z' ? 9 : 2;
        if (i + n > len) return {};
        if (var && ref) pairs.push_back(i - 3);
        ref = t == 'r';
        i += n;
    }
    const size_t extra = pieces > count ? pieces - count : 0;
    if (extra > pairs.size()) return {};
    return {pairs.end() - ptrdiff_t(extra), pairs.end()};
}

const char* blockTypeName(uint16_t t) {
    // Comprobado con el texto de los guiones (f3info opderive)
    static const char* n[] = {
        "GameMode", "MenuMode", "OnActivate", "OnAdd", "OnEquip", "OnUnequip", "OnDrop", "SayToDone",
        "OnHit", "OnHitWith", "OnDeath", "OnMurder", "OnCombatEnd", "Function", nullptr, "OnPackageStart",
        "OnPackageDone", "ScriptEffectStart", "ScriptEffectFinish", "ScriptEffectUpdate", "OnPackageChange",
        "OnLoad", "OnMagicEffectHit", "OnSell", "OnTrigger", "OnStartCombat", "OnTriggerEnter",
        "OnTriggerLeave", "OnActorEquip", "OnActorUnequip", "OnReset", "OnOpen", "OnClose", "OnGrab",
        "OnRelease", "OnDestructionStageChange", "OnFire", "OnNPCActivate"};
    return t < sizeof(n) / sizeof(n[0]) && n[t] ? n[t] : "?";
}

bool parseStatements(const std::vector<uint8_t>& code, std::vector<Statement>& out, std::string* error) {
    out.clear();
    size_t i = 0, n = code.size();
    while (i < n) {
        Statement s;
        s.offset = uint32_t(i);
        if (i + 4 > n) { setErr(error, "sentencia truncada"); return false; }
        s.op = rd16(&code[i]);
        if (s.op == kOpReference) {
            s.refIndex = rd16(&code[i + 2]);
            i += 4;
            if (i + 4 > n) { setErr(error, "ref. sin función"); return false; }
            s.op = rd16(&code[i]);
        }
        s.len = rd16(&code[i + 2]);
        i += 4;
        if (i + s.len > n) { setErr(error, "sentencia más larga que el guion"); return false; }
        s.data = s.len ? &code[i] : nullptr;
        i += s.len;
        out.push_back(s);
    }
    return true;
}

bool forEachCall(const std::vector<uint8_t>& code, const std::function<void(const CallSite&)>& fn,
                 std::string* error) {
    std::vector<Statement> st;
    if (!parseStatements(code, st, error)) return false;
    for (const Statement& s : st) {
        if (s.op >= kOpFunctionBase) {
            fn({s.op, s.refIndex, s.data, s.len, false});
        } else if (s.op == kOpIf || s.op == kOpElseIf) {
            if (s.len < 4) { setErr(error, "if corto"); return false; }
            uint16_t el = rd16(s.data + 2);
            if (4u + el > s.len) { setErr(error, "expresión de if truncada"); return false; }
            if (!walkExpression(s.data + 4, el, 0, fn, error)) return false;
        } else if (s.op == kOpSet) {
            // destino: 's'/'l'/'f' u16, o 'r' u16 + 's'/'l'/'f' u16 (variable de otro guion), o 'G' u16
            size_t k = 0;
            if (s.len >= 3 && s.data[0] == 'r') k += 3;
            if (k + 3 > s.len) { setErr(error, "set sin destino"); return false; }
            k += 3;
            if (k + 2 > s.len) { setErr(error, "set sin expresión"); return false; }
            uint16_t el = rd16(s.data + k);
            k += 2;
            if (k + el > s.len) { setErr(error, "expresión de set truncada"); return false; }
            if (!walkExpression(s.data + k, el, 0, fn, error)) return false;
        }
    }
    return true;
}

namespace {

std::string refName(const ScriptCode& sc, uint16_t idx, const ScriptNames& nm) {
    if (idx == 0 || idx > sc.refs.size()) return "ref?" + std::to_string(idx);
    const ScriptRef& r = sc.refs[idx - 1];
    if (r.isLocal) {
        const ScriptVar* v = sc.var(r.id);
        return v && !v->name.empty() ? v->name : "var" + std::to_string(r.id);
    }
    std::string e = nm.form ? nm.form(r.id) : "";
    if (!e.empty()) return e;
    char b[16];
    std::snprintf(b, sizeof b, "%08X", r.id);
    return b;
}

std::string varName(const ScriptCode& sc, uint16_t idx) {
    const ScriptVar* v = sc.var(idx);
    return v && !v->name.empty() ? v->name : "var" + std::to_string(idx);
}

std::string funcName(uint16_t op, const ScriptNames& nm) {
    std::string s = nm.function ? nm.function(op) : "";
    if (!s.empty()) return s;
    char b[16];
    std::snprintf(b, sizeof b, "Func%04X", op);
    return b;
}

// Parámetros de una llamada. Los que llevan etiqueta se entienden; lo demás sale en hex.
std::string params(const ScriptCode& sc, const uint8_t* p, uint16_t len, const ScriptNames& nm) {
    if (len < 2) return {};
    uint16_t count = rd16(p);
    std::string s;
    size_t i = 2;
    const std::vector<size_t> remote = remoteVarArgs(p, len, i, count);
    for (uint16_t k = 0; k < count && i < len; ++k) {
        uint8_t t = p[i];
        s += ' ';
        if (std::find(remote.begin(), remote.end(), i) != remote.end()) {
            s += refName(sc, rd16(p + i + 1), nm) + "." + std::to_string(rd16(p + i + 4));
            i += 6;
        } else if ((t == 'r' || t == 'G') && i + 3 <= len) {
            s += refName(sc, rd16(p + i + 1), nm);
            i += 3;
        } else if ((t == 's' || t == 'l' || t == 'f') && i + 3 <= len) {
            s += varName(sc, rd16(p + i + 1));
            i += 3;
        } else if (t == 'n' && i + 5 <= len) {
            s += std::to_string(int32_t(rd32(p + i + 1)));
            i += 5;
        } else if (t == 'z' && i + 9 <= len) {
            double d;
            std::memcpy(&d, p + i + 1, 8);
            char b[32];
            std::snprintf(b, sizeof b, "%g", d);
            s += b;
            i += 9;
        } else {
            s += "[" + hex(p + i, len - i) + "]";
            return s;
        }
    }
    if (i < len) s += " [+" + hex(p + i, len - i) + "]";
    return s;
}

std::string expression(const ScriptCode& sc, const uint8_t* p, size_t len, const ScriptNames& nm) {
    std::string s;
    size_t i = 0;
    while (i < len) {
        uint8_t c = p[i];
        if (c == ' ') { ++i; continue; }
        if (!s.empty() && s.back() != '.') s += ' ';
        if ((c >= '0' && c <= '9') || c == '.') {
            while (i < len && ((p[i] >= '0' && p[i] <= '9') || p[i] == '.' || p[i] == 'e')) s += char(p[i++]);
        } else if ((c == 's' || c == 'l' || c == 'f') && i + 3 <= len) {
            s += varName(sc, rd16(p + i + 1));
            i += 3;
        } else if ((c == 'G' || c == 'Z') && i + 3 <= len) {
            s += refName(sc, rd16(p + i + 1), nm);
            i += 3;
        } else if (c == 'r' && i + 3 <= len) {
            s += refName(sc, rd16(p + i + 1), nm) + ".";
            i += 3;
        } else if (c == 'X' && i + 5 <= len) {
            uint16_t op = rd16(p + i + 1), l = rd16(p + i + 3);
            s += "(" + funcName(op, nm) + params(sc, p + i + 5, l, nm) + ")";
            i += 5 + l;
        } else if (isOpChar(c)) {
            while (i < len && isOpChar(p[i])) s += char(p[i++]);
        } else {
            s += "[" + hex(p + i, len - i) + "]";
            break;
        }
    }
    return s;
}

}  // namespace

std::string disassemble(const ScriptCode& sc, const ScriptNames& nm) {
    std::vector<Statement> st;
    std::string err;
    std::string out;
    if (!parseStatements(sc.code, st, &err)) out += "; error: " + err + "\n";
    int indent = 0;
    for (const Statement& s : st) {
        if (s.op == kOpEnd || s.op == kOpEndIf || s.op == kOpElse || s.op == kOpElseIf) indent = indent > 0 ? indent - 1 : 0;
        std::string line(size_t(indent) * 4, ' ');
        switch (s.op) {
        case kOpBegin: {
            uint16_t bt = s.len >= 2 ? rd16(s.data) : 0;
            line += std::string("begin ") + blockTypeName(bt);
            if (s.len > 6) line += params(sc, s.data + 6, uint16_t(s.len - 6), nm);
            ++indent;
            break;
        }
        case kOpEnd: line += "end"; break;
        case kOpEndIf: line += "endif"; break;
        case kOpReturn: line += "return"; break;
        case kOpScriptName: line += "scriptname " + sc.edid; break;
        case kOpElse: line += "else"; ++indent; break;
        case kOpIf:
        case kOpElseIf:
            line += s.op == kOpIf ? "if " : "elseif ";
            if (s.len >= 4) line += expression(sc, s.data + 4, rd16(s.data + 2), nm);
            ++indent;
            break;
        case kOpSet: {
            size_t k = 0;
            std::string dst;
            if (s.len >= 3 && s.data[0] == 'r') { dst = refName(sc, rd16(s.data + 1), nm) + "."; k = 3; }
            if (k + 3 <= s.len) {
                dst += s.data[k] == 'G' ? refName(sc, rd16(s.data + k + 1), nm) : varName(sc, rd16(s.data + k + 1));
                k += 3;
            }
            line += "set " + dst + " to ";
            if (k + 2 <= s.len) line += expression(sc, s.data + k + 2, rd16(s.data + k), nm);
            break;
        }
        default:
            if (s.refIndex) line += refName(sc, s.refIndex, nm) + ".";
            if (s.op >= kOpFunctionBase)
                line += funcName(s.op, nm) + params(sc, s.data, s.len, nm);
            else {
                char b[32];
                std::snprintf(b, sizeof b, "op%04X", s.op);
                line += b;
                if (s.len) line += " [" + hex(s.data, s.len) + "]";
            }
        }
        out += line + "\n";
    }
    return out;
}

}  // namespace f3
