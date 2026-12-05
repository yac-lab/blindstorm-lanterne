#ifndef BLINDSTORM_HAL_PIEZO_H
#define BLINDSTORM_HAL_PIEZO_H

#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// Piézo sur ADC1 : échantillonne à kPiezoSampleHz par rattrapage cadencé par
/// micros() (sans delay), fenêtre de kPiezoWindowSamples points.
class PiezoAdc {
public:
    HalStatus begin() noexcept;
    /// Vrai quand une fenêtre est complète ; `peak` = crête au-dessus de la ligne de base.
    bool poll(uint32_t now_us, uint16_t& peak) noexcept;

private:
    int32_t baseline_x16_ = 0;
    uint32_t next_us_ = 0U;
    uint16_t count_ = 0U;
    uint16_t peak_ = 0U;
    bool primed_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_PIEZO_H
