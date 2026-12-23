// f3info registro <carpeta vacía> [carpeta sin permiso de escritura]
// Prueba el registro de la sesión (data/session_log.h): cuántas sesiones quedan, tope de tamaño, disco lleno, carpeta que
// no está o no deja escribir, qué líneas de la partida entran, y lo que cuesta apuntar una.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "data/session_log.h"

namespace fs = std::filesystem;
using f3::SessionLog;

namespace {

int bad = 0;
void check(const char* what, bool ok, const std::string& more = "") {
    std::printf("%s  %s%s%s\n", ok ? "OK " : "MAL", what, more.empty() ? "" : ": ", more.c_str());
    bad += !ok;
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
// Sesiones (por número) con sus trozos
std::map<std::string, std::vector<fs::path>> sessions(const fs::path& dir) {
    std::map<std::string, std::vector<fs::path>> out;
    for (const auto& e : fs::directory_iterator(dir))
        if (const std::string n = e.path().filename().string(); n.rfind("registro_", 0) == 0) out[n.substr(0, 13)].push_back(e.path());
    return out;
}
void wait(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

std::atomic<bool> full{false};
size_t fakeWrite(const void* p, size_t n, std::FILE* f) { return std::fwrite(p, 1, full ? n / 3 : n, f); }

}  // namespace

int registroCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const fs::path dir = argv[2];
    fs::create_directories(dir);
    if (!fs::is_empty(dir)) {
        std::fprintf(stderr, "la carpeta tiene que estar vacía\n");
        return 1;
    }
    SessionLog& log = SessionLog::get();
    log.line('I', "sin sesión no pasa nada");
    std::ofstream(dir / "tamano_pipboy") << "1.3";
    std::ofstream(dir / "registro_mio.txt") << "ajeno";
    std::ofstream(dir / "registro_0001_20260101-000000_1.txt.bak") << "ajeno";

    for (int i = 0; i < 8; ++i) {
        log.start(dir.string(), "sesión de prueba " + std::to_string(i));
        log.line('I', "hola");
        log.stop();
    }
    fs::remove(dir / "registro_mio.txt");
    check("los ficheros ajenos no se tocan", fs::exists(dir / "tamano_pipboy") && fs::exists(dir / "registro_0001_20260101-000000_1.txt.bak"));
    fs::remove(dir / "registro_0001_20260101-000000_1.txt.bak");
    auto all = sessions(dir);
    check("quedan las 5 últimas sesiones", all.size() == 5 && all.begin()->first == "registro_0004" && all.rbegin()->first == "registro_0008",
          std::to_string(all.size()) + " sesiones, de " + all.begin()->first + " a " + all.rbegin()->first);
    check("la última trae su cabecera y su línea", slurp(all.rbegin()->second[0]).rfind("sesión de prueba 7\n", 0) == 0 &&
                                                       slurp(all.rbegin()->second[0]).find(" I hola\n") != std::string::npos);

    // Se lee sin cerrar (la aplicación se cae): lo de hace más de 2 s y los errores ya están
    log.start(dir.string(), "caída");
    log.line('I', "una línea normal");
    wait(2600);
    check("a los 2 s ya está en el disco", slurp(log.file()).find("una línea normal") != std::string::npos);
    log.line('E', "un error");
    wait(200);
    check("un error se escribe al momento", slurp(log.file()).find("E un error") != std::string::npos);
    log.line('I', "antes de la pausa");
    log.flush();
    wait(200);
    check("al pausar también", slurp(log.file()).find("antes de la pausa") != std::string::npos);
    for (int i = 0; i < 1000; ++i) log.line('E', "shader:\nmalo");
    log.stop();
    const std::string rep = slurp(sessions(dir).rbegin()->second[0]);
    check("lo repetido se cuenta en una línea", rep.find("shader:|malo\n") != std::string::npos && rep.size() < 4000 && rep.find("veces más") != std::string::npos,
          std::to_string(rep.size()) + " bytes");

    // Tope: 12 MB apuntados deprisa
    log.start(dir.string(), "larga");
    char text[256];
    for (int i = 0; i < 100000; ++i) {
        std::snprintf(text, sizeof text, "línea %06d %s", i, std::string(100, 'x').c_str());
        log.line('I', text);
        if (i % 300 == 299) log.flush(), wait(3);
    }
    log.stop();
    size_t size = 0;
    std::string ends, begins;
    auto pieces = sessions(dir).rbegin()->second;
    std::sort(pieces.begin(), pieces.end(), [](const fs::path& a, const fs::path& b) {
        auto n = [](const fs::path& p) { const std::string s = p.stem().string(); return std::stoi(s.substr(s.rfind('_') + 1)); };
        return n(a) < n(b);
    });
    for (const fs::path& p : pieces) size += size_t(fs::file_size(p));
    begins = slurp(pieces.front()), ends = slurp(pieces.back());
    check("una sesión larga no pasa del tope", size <= SessionLog::kMaxBytes && pieces.size() == 3, std::to_string(size) + " bytes en " + std::to_string(pieces.size()) + " trozos");
    check("conserva el principio y el final", begins.find("línea 000000 ") != std::string::npos && ends.find("línea 099999 ") != std::string::npos);
    check("no se pierde nada por el camino", log.stats().lost == 0, std::to_string(log.stats().lost) + " perdidas");

    // Cola llena: no crece ni espera
    log.start(dir.string(), "ráfaga");
    wait(100);
    double worst = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50000; ++i) {
        std::snprintf(text, sizeof text, "ráfaga %06d", i);
        const auto a = std::chrono::steady_clock::now();
        log.line('I', text);
        worst = std::max(worst, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count());
    }
    const double each = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 50000;
    const uint64_t lost = log.stats().lost;
    log.stop();
    check("con la cola llena se descarta y se dice", lost > 0 && slurp(sessions(dir).rbegin()->second[0]).find("(faltan ") != std::string::npos, std::to_string(lost) + " descartadas");
    std::printf("     apuntar una línea: %.2f us de media, %.0f us la peor de 50.000\n", each, worst);

    // A ritmo de juego: 72 fotogramas por segundo con 5 líneas cada uno, mientras se escribe
    log.start(dir.string(), "a ritmo de juego");
    std::vector<double> frames;
    for (int f = 0; f < 360; ++f) {
        const auto a = std::chrono::steady_clock::now();
        for (int i = 0; i < 5; ++i) {
            std::snprintf(text, sizeof text, "fotograma %d, línea %d", f, i);
            log.line(f % 50 ? 'I' : 'E', text);
        }
        frames.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count());
        wait(13);
    }
    log.stop();
    std::sort(frames.begin(), frames.end());
    check("a ritmo de juego cuesta menos de 0,2 ms por fotograma", frames[frames.size() * 99 / 100] < 200 && log.stats().lost == 0,
          "mediana " + std::to_string(int(frames[frames.size() / 2])) + " us, 99 % " + std::to_string(int(frames[frames.size() * 99 / 100])) + " us, peor " + std::to_string(int(frames.back())) + " us");

    // Disco lleno, y luego con sitio otra vez
    log.writer = fakeWrite;
    log.start(dir.string(), "disco lleno");
    log.line('E', "antes");
    wait(200);
    full = true;
    log.line('E', "esta no cabe en el disco");
    wait(200);
    full = false;
    log.line('E', "ya hay sitio");
    wait(200);
    log.stop();
    log.writer = nullptr;
    const std::string holes = slurp(sessions(dir).rbegin()->second[0]);
    check("con el disco lleno sigue, y se recupera al haber sitio", holes.find("antes") != std::string::npos && holes.find("ya hay sitio") != std::string::npos &&
                                                                     holes.find("(faltan ") != std::string::npos && log.stats().failures == 1);

    // Carpetas que no valen
    std::vector<std::string> dirs = {(dir / "no" / "está").string(), (dir / "tamano_pipboy").string(), ""};
    if (argc > 3) dirs.push_back(argv[3]);
    for (const std::string& d : dirs) {
        log.start(d, "nada");
        for (int i = 0; i < 100; ++i) log.line('E', std::to_string(i).c_str());
        wait(100);
        const std::string file = log.file();
        log.stop();
        check("si no se puede escribir ahí, no pasa nada", file.empty(), "«" + d + "»");
    }

    // Muchos hilos a la vez, y parar en medio
    log.start(dir.string(), "hilos");
    std::vector<std::thread> many;
    for (int t = 0; t < 6; ++t)
        many.emplace_back([t] {
            for (int i = 0; i < 3000; ++i) SessionLog::get().line('I', ("hilo " + std::to_string(t) + " " + std::to_string(i)).c_str());
        });
    wait(1);
    log.stop();
    for (std::thread& t : many) t.join();
    bool whole = true;
    std::istringstream lines(slurp(sessions(dir).rbegin()->second[0]));
    std::string l;
    for (std::getline(lines, l); std::getline(lines, l);) whole = whole && l.size() > 15 && l[2] == ':' && l[12] == ' ' && (l[13] == 'I' || l.find("(faltan ") != std::string::npos);
    check("con varios hilos no se mezclan las líneas", whole);
    check("al final siguen siendo 5 sesiones", sessions(dir).size() == 5);

    check("lo técnico de la partida entra", SessionLog::technical("SetStage CG02 12") && SessionLog::technical("  error en X: y") && SessionLog::technical("celda Vault101d: 3") &&
                                                SessionLog::technical("diálogo: X dice 000784BE 1/3"));
    check("lo demás no", !SessionLog::technical("  nombre del jugador: Ana") && !SessionLog::technical("  [menú] Hola: texto  <0: Sí>") &&
                             !SessionLog::technical("  botón 0 (Sí)") && !SessionLog::technical("  (caras) editor de cara: x"));
    std::printf(bad ? "HAY FALLOS: %d mal\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}
