#ifndef BLINDSTORM_HAL_PIEZO_H
#define BLINDSTORM_HAL_PIEZO_H

#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"

namespace bs::hal {

/// Piézo sur ADC1 : échantillonne à kPiezoSampleHz par rattrapage cadencé par
/// micros() (sans delay), fenêtre de kPiezoWindowSamples points.
/// Une fenêtre ayant perdu des échantillons (retard > kMaxLagUs) est abandonnée ;
/// une fenêtre touchant les rails ADC est marquée écrêtée.
class PiezoAdc {
public:
    HalStatus begin() noexcept;
    /// Vrai quand une fenêtre complète et continue est prête ; `peak` = crête au-dessus
    /// de la ligne de base, `clipped` = au moins un échantillon aux rails ADC, `level` =
    /// niveau moyen.
    bool poll(uint32_t now_us, uint16_t& peak, bool& clipped, uint16_t& level) noexcept;
    uint32_t droppedWindows() const noexcept { return dropped_windows_; }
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
    uint32_t dropped_windows_ = 0U;
    uint32_t sum_ = 0U;
    uint16_t count_ = 0U;
    uint16_t peak_ = 0U;
#if BS_DIAG_TEXT
    uint16_t diagnostic_peak_ = 0U;
#endif
    bool primed_ = false;
    bool clipped_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_PIEZO_H
