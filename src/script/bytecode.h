// Recorrido del bytecode compilado de los guiones de Fallout 3 (SCDA).
//
// Formato (deducido de los propios datos, comparando con el texto SCTX):
//   sentencia  = u16 opcode, u16 longitud, datos[longitud]
//   0x10 begin   datos = u16 tipo de bloque, u32 bytes del bloque, [parámetros]
//   0x11 end, 0x19 endif, 0x1E return, 0x1D scriptname: sin datos
//   0x15 set     datos = destino, u16 longitud expr, expresión
//   0x16 if / 0x18 elseif  datos = u16 salto, u16 longitud expr, expresión
//   0x17 else    datos = u16 salto
//   0x1C ref.    u16 índice de referencia y a continuación la sentencia de la función (sin cabecera 0x1C)
//   >= 0x1000    llamada a función: datos = u16 nº de parámetros, parámetros
// Las expresiones van en notación polaca inversa, con espacios entre fichas: números en texto,
// operadores en texto, 's'/'l'/'f' + u16 variable local, 'r' + u16 referencia, 'G' + u16 global,
// 'X' + u16 opcode + u16 longitud + parámetros = llamada a función dentro de la expresión.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "script/script_data.h"

namespace f3 {

enum ScriptOp : uint16_t {
    kOpBegin = 0x10, kOpEnd = 0x11, kOpShort = 0x12, kOpLong = 0x13, kOpFloat = 0x14,
    kOpSet = 0x15, kOpIf = 0x16, kOpElse = 0x17, kOpElseIf = 0x18, kOpEndIf = 0x19,
    kOpReference = 0x1C, kOpScriptName = 0x1D, kOpReturn = 0x1E, kOpRef = 0x1F,
    kOpFunctionBase = 0x1000,
};

// Una sentencia de nivel superior
struct Statement {
    uint32_t offset = 0;    // en el bytecode
    uint16_t op = 0;
    uint16_t refIndex = 0;  // 1..n si va precedida de 0x1C (ref.Funcion)
    const uint8_t* data = nullptr;
    uint16_t len = 0;
};

bool parseStatements(const std::vector<uint8_t>& code, std::vector<Statement>& out, std::string* error = nullptr);

// Llamada a función encontrada en el bytecode (sentencia o dentro de una expresión)
struct CallSite {
    uint16_t op;
    uint16_t refIndex;  // 0 si no lleva referencia delante
    const uint8_t* params;  // empieza por u16 nº de parámetros (si len > 0)
    uint16_t len;
    bool inExpression;
};
// Recorre todas las llamadas a función de un guion. Devuelve false si el bytecode no se entiende.
bool forEachCall(const std::vector<uint8_t>& code, const std::function<void(const CallSite&)>& fn,
                 std::string* error = nullptr);

// «Dueño.variable» como parámetro ocupa dos piezas seguidas ('r' u16 y la variable, 's'/'l'/'f' u16), y solo la cuenta lo
// distingue de dos parámetros sueltos: si hay más piezas que parámetros, las que sobran van unidas a la referencia de
// delante. De haber donde elegir, las del final: delante suele ir el objeto o el mensaje.
// p + from es donde empiezan los parámetros con etiqueta que quedan (count); devuelve dónde está cada pareja.
std::vector<size_t> remoteVarArgs(const uint8_t* p, size_t len, size_t from, size_t count);

// Nombres para el desensamblado
struct ScriptNames {
    std::function<std::string(uint16_t op)> function;      // opcode -> nombre
    std::function<std::string(uint32_t formId)> form;      // formID -> EditorID
};

// Texto legible del guion (una sentencia por línea). Lo que no entiende lo muestra en hexadecimal.
std::string disassemble(const ScriptCode& sc, const ScriptNames& names);

const char* blockTypeName(uint16_t t);

}  // namespace f3
