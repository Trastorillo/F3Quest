// Registro de la sesión en ficheros de texto, para poder leerlo después: el de Android solo guarda unos minutos.
// Quien apunta (el hilo de pintar, sobre todo) solo copia la línea a un búfer fijo: ni reserva memoria ni toca el disco.
// Un hilo aparte lo escribe cada kFlushSeconds, y al momento si es un error o se pide con flush(). Si no se puede escribir,
// se pierden esas líneas y el juego sigue igual. No envía nada a ningún sitio.
//
// Ficheros: registro_<número>_<fecha>_<trozo>.txt. Quedan las kKeep últimas sesiones. Cada sesión ocupa kMaxBytes como
// mucho: el primer trozo (el arranque) se conserva y, de los demás, los dos últimos (lo que pasaba al acabar).
#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace f3 {

class SessionLog {
public:
    static constexpr int kKeep = 5;
    static constexpr size_t kFirstBytes = 1024 * 1024, kPieceBytes = 512 * 1024;
    static constexpr size_t kMaxBytes = kFirstBytes + 2 * kPieceBytes;
    static constexpr size_t kQueueBytes = 64 * 1024;  // lo que cabe entre dos escrituras
    static constexpr double kFlushSeconds = 2, kRetrySeconds = 30;

    static SessionLog& get();
    // Empieza una sesión en dir. header: primera línea (versión y commit)
    void start(const std::string& dir, const std::string& header);
    void stop();                                   // escribe lo que quede y cierra
    void line(char level, const char* text);       // sin sesión no hace nada
    void flush();                                  // que se escriba ya, sin esperar a que acabe

    struct Stats { uint64_t lines = 0, lost = 0, failures = 0; };
    Stats stats() const;
    std::string tail(size_t most) const;           // el final de lo ya escrito, en líneas enteras
    std::string file() const;                      // el trozo que se está escribiendo (vacío: ninguno)
    // Para las pruebas: hace de fwrite (disco lleno)
    size_t (*writer)(const void*, size_t, std::FILE*) = nullptr;

    // De lo que cuenta la partida, lo técnico: fases, celdas, errores de guion, cargas y qué INFO dice quién. Fuera quedan
    // los textos de los diálogos, los menús, el nombre del jugador y su cara.
    static bool technical(const char* text);

private:
    SessionLog();
    ~SessionLog();
    struct Impl;
    Impl* d;
};

}  // namespace f3
