#ifndef BLINDSTORM_HAL_RADAR_H
#define BLINDSTORM_HAL_RADAR_H

#include <stddef.h>
#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// UART1 vers HLK-LD2420 : lecture non bloquante des octets disponibles.
class RadarUart {
public:
    HalStatus begin() noexcept;
    /// Copie au plus `cap` octets déjà reçus (0 si rien). Ne bloque jamais.
    size_t read(uint8_t* out, size_t cap) noexcept;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_RADAR_H
