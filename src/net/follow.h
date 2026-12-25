// El invitado va con el anfitrión: qué tiene que hacer el invitado para estar en la celda del otro y a su lado. Solo decide;
// cargar y moverse lo hace quien lo usa (android/main.cpp, y un invitado de mentira en f3info red).
#pragma once
#include <cstdint>

#include "net/protocol.h"

namespace f3net {

class Follow {
public:
    static constexpr double kRetry = 10;  // s hasta volver a intentar una celda que no se pudo cargar
    enum class Do {
        kNothing,
        kLoad,    // cargar host.place y aparecer donde está el anfitrión
        kBeside   // ya en su celda: ponerse a su lado
    };
    // En cada fotograma. host: la postura del anfitrión, o nullptr si no hay. hostId: Link::friendId(). place: dónde está el
    // invitado (0: en ningún sitio). loading: hay una carga en marcha
    Do update(double now, const Pose* host, uint32_t hostId, uint32_t place, bool loading) {
        if (!host || !hostId || !host->place || loading) return Do::kNothing;
        if (hostId != id_) {
            id_ = hostId;
            asked_ = 0;  // el reintento de la misma celda solo corresponde al anfitrión anterior
            beside_ = true;
        }
        if (host->place != place) {
            beside_ = true;
            if (asked_ == host->place && now - askedAt_ < kRetry) return Do::kNothing;  // no se pudo: se espera
            asked_ = host->place, askedAt_ = now;
            return Do::kLoad;
        }
        asked_ = 0;
        if (!beside_) return Do::kNothing;
        beside_ = false;
        return Do::kBeside;
    }
    // La celda del anfitrión no se ha podido cargar
    bool failed(const Pose* host, uint32_t place, bool loading) const { return host && !loading && asked_ && host->place == asked_ && place != asked_; }

private:
    uint32_t id_ = 0, asked_ = 0;
    double askedAt_ = 0;
    bool beside_ = true;
};

}  // namespace f3net
