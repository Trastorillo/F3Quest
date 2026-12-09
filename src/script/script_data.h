// Guiones compilados de Fallout 3 tal como vienen en el ESM: registros SCPT y guiones de resultado
// incrustados (etapas de misión, respuestas de diálogo). Solo se leen; el programa no lleva ninguno.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "data/esm.h"

namespace f3 {

// Referencia de un guion: SCRO (un formulario del ESM) o SCRV (una variable local del propio guion)
struct ScriptRef {
    bool isLocal = false;
    uint32_t id = 0;  // formID o índice de variable
};

struct ScriptVar {
    uint32_t index = 0;
    bool isInt = false;  // short/long/int; si no, float (las ref se guardan también así)
    std::string name;
};

// Tipos de guion (SCHR)
enum ScriptType : uint16_t { kScriptObject = 0, kScriptQuest = 1, kScriptEffect = 0x100 };

struct ScriptCode {
    uint32_t formId = 0;  // 0 en los incrustados
    std::string edid;
    uint16_t type = 0;
    uint16_t flags = 0;
    uint32_t varCount = 0;
    std::vector<uint8_t> code;  // SCDA: bytecode
    std::string source;         // SCTX: texto (solo para depurar y comprobar el desensamblador)
    std::vector<ScriptRef> refs;  // índice 1..n en el bytecode = refs[n-1]
    std::vector<ScriptVar> vars;

    bool empty() const { return code.empty(); }
    const ScriptVar* var(uint32_t index) const {
        for (const ScriptVar& v : vars)
            if (v.index == index) return &v;
        return nullptr;
    }
};

// Lee los subregistros de guion a partir de subs[i] (SCHR, SCDA, SCTX, SLSD, SCVR, SCRO, SCRV) y
// devuelve el índice del primero que ya no es de guion.
size_t readScriptSubs(const std::vector<SubRecord>& subs, size_t i, ScriptCode& out);
bool isScriptSub(uint32_t type);

// Registro SCPT completo
bool loadScript(const EsmFile& esm, const Record& r, ScriptCode& out);

}  // namespace f3
