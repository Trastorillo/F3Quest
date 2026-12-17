// Lector de archivos BSA de Fallout 3 (versión 104).
#pragma once
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace f3 {

class BsaArchive {
public:
    struct Entry {
        std::string path;  // en minúsculas y con '\' como separador, como lo guarda el juego
        uint32_t offset;
        uint32_t size;     // bytes en el archivo (sin el bit de compresión)
        bool compressed;
    };

    ~BsaArchive();
    bool open(const std::string& file, std::string* error = nullptr);
    // Con un fichero ya abierto (por ejemplo, un descriptor del selector de Android). Pasa a ser del archivo.
    bool open(FILE* f, std::string* error = nullptr);
    const std::vector<Entry>& entries() const { return entries_; }
    const Entry* find(const std::string& path) const;  // acepta '/' o '\' y mayúsculas
    bool read(const Entry& e, std::vector<uint8_t>& out, std::string* error = nullptr) const;

    static std::string normalize(const std::string& path);

private:
    FILE* f_ = nullptr;
    mutable std::mutex mu_;  // varios hilos leen a la vez (celdas, animaciones, armas)
    uint32_t archiveFlags_ = 0;
    std::vector<Entry> entries_;
    std::unordered_map<std::string, size_t> index_;
};

}  // namespace f3
