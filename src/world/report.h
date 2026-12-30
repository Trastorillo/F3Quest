// Report a Problem (Ajustes): un issue de GitHub ya relleno, que se abre en el navegador de las gafas. Lo envía el jugador, con su
// cuenta y después de leerlo; aquí no se manda nada. Es público: del registro se quita lo del juego con amigos y las direcciones de red.
#pragma once
#include <cstddef>
#include <string>

namespace f3 {

constexpr const char* kReportLabel = "Report a Problem";

struct ReportInfo {
    std::string version, headset;  // "3.0.1 (abc1234)", "Quest 3S"
    std::string place, state;      // vacíos en la pantalla de título
};
// El registro, sin lo que no debe salir. brief: además, sin las cifras de rendimiento de cada pocos segundos
std::string reportLog(const std::string& raw, bool brief);
// Donde se escribe el issue. Cabe en un enlace: del registro (reportLog, brief) solo lo último
constexpr size_t kReportUrl = 6000;
std::string reportUrl(const ReportInfo& i, const std::string& log);

}  // namespace f3
