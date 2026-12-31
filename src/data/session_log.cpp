#include "data/session_log.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

namespace f3 {
namespace {

using Clock = std::chrono::steady_clock;
constexpr size_t kLine = 1100;

// Número de sesión de un fichero nuestro; -1 si no lo es
int sessionOf(const std::string& name) {
    int number = 0, day = 0, hour = 0, piece = 0, used = 0;
    if (std::sscanf(name.c_str(), "registro_%d_%8d-%6d_%d.txt%n", &number, &day, &hour, &piece, &used) != 4) return -1;
    return used == int(name.size()) && number >= 0 ? number : -1;
}

}  // namespace

struct SessionLog::Impl {
    // Lo que tocan los hilos que apuntan, siempre con el cerrojo y por muy poco tiempo
    mutable std::mutex m;
    std::condition_variable wake;
    char buffers[2][kQueueBytes];
    char* fill = buffers[0];
    size_t used = 0;
    char last[kLine] = "";      // la última línea, para no repetirla
    uint32_t repeated = 0;
    uint64_t pendingLost = 0;
    Stats stats;
    bool on = false, quit = false, asked = false;
    int64_t zone = 0;           // hora local - UTC (s)

    std::mutex control;         // start y stop
    std::thread thread;
    // Solo del hilo que escribe
    std::string dir, stem, header, path;
    std::FILE* f = nullptr;
    int piece = 0;
    size_t size = 0;
    bool opened = false;
    Clock::time_point retry{};

    // Con el cerrojo puesto
    // spare: usa el hueco reservado para los avisos del propio registro
    bool put(char level, const char* text, size_t n, bool spare = false) {
        n = std::min(n, kLine - 32);
        if (used + n + 32 > kQueueBytes - (spare ? 0 : 256)) {
            ++stats.lost, ++pendingLost;
            return false;
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count() + zone * 1000;
        const int day = int((ms % 86400000 + 86400000) % 86400000);
        char* p = fill + used;
        int h = std::snprintf(p, 32, "%02d:%02d:%02d.%03d %c ", day / 3600000, day / 60000 % 60, day / 1000 % 60, day % 1000, level);
        for (size_t i = 0; i < n; ++i) p[size_t(h) + i] = text[i] == '\n' || text[i] == '\r' ? '|' : text[i];
        p[size_t(h) + n] = '\n';
        used += size_t(h) + n + 1;
        ++stats.lines;
        return true;
    }
    void putRepeated() {
        if (!repeated) return;
        char t[64];
        const int n = std::snprintf(t, sizeof t, "(la anterior, %u veces más)", repeated);
        repeated = 0;
        put('I', t, size_t(n), true);
    }

    std::string pieceName(int i) const { return dir + "/" + stem + "_" + std::to_string(i) + ".txt"; }

    // Número siguiente al más alto y sitio para esta sesión. El reloj puede estar mal: manda el número, no la fecha
    void rotate() {
        namespace fs = std::filesystem;
        std::map<int, std::vector<fs::path>> found;
        std::error_code ec;
        for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code own;
            if (!it->is_regular_file(own)) continue;
            if (const int n = sessionOf(it->path().filename().u8string()); n >= 0) found[n].push_back(it->path());
        }
        const int number = found.empty() ? 1 : found.rbegin()->first + 1;
        while (int(found.size()) > kKeep - 1) {
            for (const fs::path& p : found.begin()->second) fs::remove(p, ec);
            found.erase(found.begin());
        }
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char s[64], when[32];
        std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
        std::snprintf(s, sizeof s, "registro_%04d_%s", number, when);
        stem = s;
    }
    bool open() {
        if (f) return true;
        if (opened && Clock::now() < retry) return false;
        retry = Clock::now() + std::chrono::seconds(int(kRetrySeconds));
        opened = true;
        try {
            if (stem.empty()) rotate();
            f = std::fopen(pieceName(piece + 1).c_str(), "ab");
        } catch (...) {
            f = nullptr;
        }
        if (!f) return false;
        std::setvbuf(f, nullptr, _IONBF, 0);  // ya va a trozos grandes, y así no se queda nada dentro
        ++piece;
        size = 0;
        const std::string now = pieceName(piece);
        {
            std::lock_guard<std::mutex> lock(m);
            path = now;
        }
        if (piece > 3) std::remove(pieceName(piece - 2).c_str());  // quedan el primero y los dos últimos
        return true;
    }
    void write(const SessionLog& own, const char* p, size_t n) {
        size_t lines = size_t(std::count(p, p + n, '\n'));
        while (n) {
            const size_t cap = piece <= 1 ? kFirstBytes : kPieceBytes;
            if (f && size + kLine > cap) std::fclose(f), f = nullptr, opened = false;  // el siguiente trozo
            if (!open()) break;
            // Líneas enteras que quepan
            size_t part = n;
            const size_t room = (piece <= 1 ? kFirstBytes : kPieceBytes) - size;
            if (part > room)
                for (part = room; part && p[part - 1] != '\n';) --part;
            const size_t done = own.writer ? own.writer(p, part, f) : std::fwrite(p, 1, part, f);
            size += done;
            lines -= size_t(std::count(p, p + done, '\n'));
            if (done != part) {
                std::clearerr(f);
                break;  // disco lleno: esto se pierde; con lo siguiente se vuelve a probar
            }
            p += part, n -= part;
        }
        if (n) {
            std::lock_guard<std::mutex> lock(m);
            stats.lost += lines, pendingLost += lines, ++stats.failures;
        }
    }
    void run(const SessionLog& own) {
        const std::string head = header + "\n";
        write(own, head.data(), head.size());
        std::unique_lock<std::mutex> lock(m);
        for (;;) {
            wake.wait_for(lock, std::chrono::milliseconds(int(kFlushSeconds * 1000)), [&] { return quit || asked; });
            asked = false;
            const bool last = quit;
            putRepeated();
            if (pendingLost) {
                char t[64];
                const int n = std::snprintf(t, sizeof t, "(faltan %llu líneas)", static_cast<unsigned long long>(pendingLost));
                if (put('E', t, size_t(n), true)) pendingLost = 0;
            }
            const char* full = fill;
            const size_t n = used;
            fill = fill == buffers[0] ? buffers[1] : buffers[0];
            used = 0;
            lock.unlock();
            if (n) write(own, full, n);
            lock.lock();
            if (last) break;
        }
        path.clear();
        if (f) std::fclose(f), f = nullptr;
    }
};

SessionLog::SessionLog() : d(new Impl) {}
SessionLog::~SessionLog() {
    stop();
    delete d;
}

SessionLog& SessionLog::get() {
    static SessionLog log;
    return log;
}

void SessionLog::start(const std::string& dir, const std::string& header) {
    stop();
    std::lock_guard<std::mutex> control(d->control);
    d->dir = dir, d->header = header;
    d->stem.clear();
    d->piece = 0, d->size = 0, d->opened = false;
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
    const int64_t zone = int64_t(_mkgmtime(&local)) - int64_t(t);
#else
    localtime_r(&t, &local);
    const int64_t zone = int64_t(local.tm_gmtoff);
#endif
    {
        std::lock_guard<std::mutex> lock(d->m);
        d->zone = zone;
        d->used = 0, d->repeated = 0, d->pendingLost = 0, d->last[0] = 0;
        d->stats = Stats();
        d->quit = d->asked = false;
        d->on = true;
    }
    try {
        d->thread = std::thread([this] { d->run(*this); });
    } catch (const std::system_error&) {
        std::lock_guard<std::mutex> lock(d->m);
        d->on = false;  // sin hilo no hay registro
    }
}

void SessionLog::stop() {
    std::lock_guard<std::mutex> control(d->control);
    if (!d->thread.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(d->m);
        d->on = false, d->quit = true;
    }
    d->wake.notify_all();
    d->thread.join();
}

void SessionLog::line(char level, const char* text) {
    const size_t n = std::strlen(text);
    bool now = level == 'E';
    {
        std::lock_guard<std::mutex> lock(d->m);
        if (!d->on) return;
        if (!std::strncmp(d->last, text, kLine - 1)) {  // un error en cada fotograma no llena el fichero
            ++d->repeated;
            return;
        }
        d->putRepeated();
        std::snprintf(d->last, sizeof d->last, "%s", text);
        d->put(level, text, n);
        if (now) d->asked = true;
    }
    if (now) d->wake.notify_one();
}

void SessionLog::flush() {
    {
        std::lock_guard<std::mutex> lock(d->m);
        d->asked = true;
    }
    d->wake.notify_one();
}

SessionLog::Stats SessionLog::stats() const {
    std::lock_guard<std::mutex> lock(d->m);
    return d->stats;
}

std::string SessionLog::file() const {
    std::lock_guard<std::mutex> lock(d->m);
    return d->path;
}

std::string SessionLog::tail(size_t most) const {
    const std::string path = file();
    if (path.empty()) return "";
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    const std::streamoff size = in ? std::streamoff(in.tellg()) : 0;
    if (size <= 0) return "";
    std::string s(size_t(std::min<std::streamoff>(size, std::streamoff(most))), 0);
    in.seekg(size - std::streamoff(s.size()));
    in.read(s.data(), std::streamsize(s.size()));
    s.resize(size_t(std::max<std::streamsize>(0, in.gcount())));
    const size_t first = std::streamoff(s.size()) < size ? s.find('\n') : std::string::npos;
    return first == std::string::npos ? s : s.substr(first + 1);
}

bool SessionLog::technical(const char* text) {
    while (*text == ' ') ++text;
    for (const char* p : {"SetStage ", "StartQuest ", "StopQuest ", "CompleteQuest ", "misión completada", "misión fallida", "error en ",
                          "demasiados guiones", "celda ", "zona ", "diálogo: ", "cargar: ", "partida nueva", "partida cargada", "partida de PC: ",
                          "(aún no se hace) ", "el jugador cruza ", "MoveTo: ", "no se puede poner el vídeo", "se sale del juego", "combate: ", "esperar o viajar: ", "viajar: ", "viaje rápido", "el jugador sale "})
        if (!std::strncmp(text, p, std::strlen(p))) return true;
    return false;
}

}  // namespace f3
