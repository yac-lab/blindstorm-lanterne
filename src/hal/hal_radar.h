#ifndef BLINDSTORM_HAL_RADAR_H
#define BLINDSTORM_HAL_RADAR_H

#include <stddef.h>
#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// UART1 vers HLK-LD2420 : lecture et écriture non bloquantes (délai nul).
/// La séquence d'init (mode énergie 0x04) est pilotée par core::Ld2420Bootstrap.
class RadarUart {
public:
    HalStatus begin() noexcept;
    /// Copie au plus `cap` octets déjà reçus (0 si rien). Ne bloque jamais.
    size_t read(uint8_t* out, size_t cap) noexcept;
    /// Envoie une commande complète, ou rien (0) si le tampon TX n'a pas la place.
    size_t write(const uint8_t* data, size_t len) noexcept;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_RADAR_H
