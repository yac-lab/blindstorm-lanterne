#ifndef BLINDSTORM_HAL_BLE_H
#define BLINDSTORM_HAL_BLE_H

#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// Repérage RF passif : scan BLE passif court, lancé en tâche de fond toutes les
/// kBleScanPeriodMs. Les adresses sont dédupliquées dans un tableau statique.
class BleScanner {
public:
    static constexpr uint32_t kBleScanPeriodMs = 30000U;
    static constexpr uint32_t kBleScanDurationS = 2U;

    HalStatus begin() noexcept;
    /// Vrai quand un scan vient de se terminer ; `count` = appareils uniques (saturé à 255).
    bool poll(uint32_t now_ms, uint16_t& count) noexcept;

private:
    uint32_t next_scan_ms_ = 0U;
    bool scanning_ = false;
    bool ready_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_BLE_H
