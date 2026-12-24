// Intérprete del bytecode de los guiones de Fallout 3 (ver bytecode.h para el formato).
// No sabe nada del mundo: las funciones las resuelve un ScriptHost.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "script/script_data.h"
#include "world/quest.h"

namespace f3 {

// Argumento ya decodificado de una llamada
struct ScriptArg {
    enum Kind { kNumber, kForm, kCode, kString } kind = kNumber;
    double num = 0;     // kNumber (también kCode: valor de actor, grupo de animación, sexo...)
    uint32_t form = 0;  // kForm
    std::string str;    // kString
};

// Variables locales de una instancia de guion (de una misión o de una referencia)
struct ScriptLocals {
    std::unordered_map<uint32_t, double> v;
    double get(uint32_t i) const {
        auto it = v.find(i);
        return it == v.end() ? 0.0 : it->second;
    }
};

// Llamada que el intérprete pasa al anfitrión
struct ScriptCall {
    uint16_t op = 0;
    uint32_t self = 0;     // referencia que ejecuta el guion (0 en guiones de misión)
    uint32_t target = 0;   // sobre quién se llama: ref.Funcion, o self si no lleva referencia
    bool explicitTarget = false;
    std::vector<ScriptArg> args;
    const ScriptCode* script = nullptr;
};

class ScriptHost {
public:
    virtual ~ScriptHost() = default;
    virtual double call(const ScriptCall& c) = 0;
    // Variables de otro guion: misión (formID de QUST) o referencia con guion
    virtual double getRemoteVar(uint32_t owner, uint32_t index) = 0;
    virtual void setRemoteVar(uint32_t owner, uint32_t index, double value) = 0;
    virtual double getGlobal(uint32_t glob) = 0;
    virtual void setGlobal(uint32_t glob, double value) = 0;
    // Sobre quién se mira una condición que no es ni el sujeto ni su objetivo: 3 con quien pelea el sujeto, 4 su
    // referencia enlazada. 0 si no hay.
    virtual uint32_t conditionRef(uint32_t runOn, uint32_t subject) { (void)runOn; (void)subject; return 0; }
    // ¿Se ejecuta este begin? (tipo de bloque y su parámetro, p. ej. MenuMode 1036)
    virtual bool blockMatches(uint16_t blockType, const std::vector<ScriptArg>& params, uint16_t wanted) {
        (void)params;
        return blockType == wanted;
    }
};

// Ejecuta un guion. Si tiene bloques begin/end, solo los de tipo blockType; si no los tiene (guiones
// de resultado de etapas y diálogos), todo. Devuelve false y error si el bytecode no se entiende.
bool runScript(const ScriptCode& sc, ScriptLocals& locals, uint32_t self, ScriptHost& host, uint16_t blockType,
               std::string* error = nullptr);
bool hasBlock(const ScriptCode& sc, uint16_t blockType);

// Decodifica los parámetros de una llamada (sentencia o 'X' de una expresión)
std::vector<ScriptArg> decodeArgs(uint16_t op, const uint8_t* p, uint16_t len, const ScriptCode& sc,
                                  const ScriptLocals& locals, ScriptHost& host);

// Condiciones (CTDA): la función se llama sobre subject (o target / reference según runOn)
bool evalConditions(const std::vector<Condition>& cs, uint32_t subject, uint32_t target, ScriptHost& host,
                    const std::unordered_map<uint32_t, bool>* formExists = nullptr);

// Comparación de una condición ya evaluada
bool compareCondition(uint8_t op, double a, double b);

}  // namespace f3
