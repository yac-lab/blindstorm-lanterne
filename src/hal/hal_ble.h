#ifndef BLINDSTORM_HAL_BLE_H
#define BLINDSTORM_HAL_BLE_H

#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// Repérage RF passif : scan BLE passif court, lancé en tâche de fond toutes les
/// kBleScanPeriodMs. Strictement borné : arrêt forcé après kBleScanWindowMs ou dès
/// kBleMaxResults adresses uniques (tableau statique, dédupliqué).
class BleScanner {
public:
    static constexpr uint32_t kBleScanPeriodMs = 30000U;
    static constexpr uint32_t kBleScanDurationS = 2U;    // plafond côté pile BLE
    static constexpr uint32_t kBleScanWindowMs = 1500U;  // borne réelle (arrêt forcé)
    static constexpr uint16_t kBleMaxResults = 32U;

    HalStatus begin() noexcept;
    /// Vrai quand un scan vient de se terminer ; `count` = appareils uniques.
    /// `allow_start` = faux pendant le chemin critique (TX LoRa, trame en attente) :
    /// aucun nouveau scan n'est alors lancé.
    bool poll(uint32_t now_ms, bool allow_start, uint16_t& count) noexcept;

private:
    uint32_t next_scan_ms_ = 0U;
    uint32_t scan_end_ms_ = 0U;
    bool scanning_ = false;
    bool ready_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_BLE_H
