#ifndef BLINDSTORM_HAL_PIEZO_H
#define BLINDSTORM_HAL_PIEZO_H

#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"

namespace bs::hal {

/// Piézo sur ADC1 : échantillonne à kPiezoSampleHz par rattrapage cadencé par
/// micros() (sans delay), fenêtre de kPiezoWindowSamples points.
class PiezoAdc {
public:
    HalStatus begin() noexcept;
    /// Vrai quand une fenêtre est complète ; `peak` = crête au-dessus de la ligne de base.
    bool poll(uint32_t now_us, uint16_t& peak) noexcept;
#if BS_DIAG_TEXT
    uint16_t takeDiagnosticPeak() noexcept {
        const uint16_t peak = diagnostic_peak_;
        diagnostic_peak_ = 0U;
        return peak;
    }
#endif

private:
    int32_t baseline_x16_ = 0;
    uint32_t next_us_ = 0U;
    uint16_t count_ = 0U;
    uint16_t peak_ = 0U;
#if BS_DIAG_TEXT
    uint16_t diagnostic_peak_ = 0U;
#endif
    bool primed_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_PIEZO_H
