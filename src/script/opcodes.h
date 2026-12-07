// Tabla propia de funciones de guion de Fallout 3: opcode -> nombre.
// Los nombres son los de la documentación pública del GECK; los opcodes se han comprobado
// comparando el bytecode con el texto de los guiones del ESM del usuario (f3info opderive).
#pragma once
#include <cstdint>
#include <string>

namespace f3 {

const char* opcodeName(uint16_t op);             // nullptr si no está en la tabla
uint16_t opcodeByName(const std::string& name);  // 0 si no está (sin distinguir mayúsculas)

}  // namespace f3
