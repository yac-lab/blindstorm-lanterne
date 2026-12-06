#ifndef BLINDSTORM_HAL_BLE_H
#define BLINDSTORM_HAL_BLE_H

#include <stdint.h>

#include "core/hal_status.h"

namespace bs::hal {

/// Repérage RF passif : scan BLE passif court, lancé en tâche de fond toutes les
/// kBleScanPeriodMs. Strictement borné : arrêt forcé après kBleScanWindowMs ou dès
/// kBleMaxResults adresses uniques (tableau statique, dédupliqué). Seuls les appareils
/// proches (RSSI >= kBleRssiMinDbm) sont comptés. Vie privée : seul le nombre sort de
/// ce module ; les adresses restent en RAM le temps du scan puis sont effacées.
class BleScanner {
public:
    static constexpr uint32_t kBleScanPeriodMs = 10000U;
    static constexpr uint32_t kBleScanDurationS = 2U;    // plafond côté pile BLE
    static constexpr uint32_t kBleScanWindowMs = 1500U;  // borne réelle (arrêt forcé)
    static constexpr uint32_t kBleDrainMs = 100U;        // attente avant clearResults()
    static constexpr uint16_t kBleMaxResults = 32U;
    // Environ 5-15 m en champ libre pour un téléphone (0 dBm émis) : écarte les
    // appareils lointains (> ~20-40 m) tout en gardant une marge pour un obstacle.
    static constexpr int kBleRssiMinDbm = -85;

    HalStatus begin() noexcept;
    /// Vrai quand un scan vient de se terminer ; `count` = maximum des appareils proches
    /// uniques vus sur les deux derniers scans (lissage contre les annonces intermittentes).
    /// `allow_start` = faux pendant le chemin critique (TX LoRa, trame en attente) :
    /// aucun nouveau scan n'est alors lancé.
    bool poll(uint32_t now_ms, bool allow_start, uint16_t& count) noexcept;

private:
    uint32_t next_scan_ms_ = 0U;
    uint32_t scan_end_ms_ = 0U;
    uint32_t drain_until_ms_ = 0U;
    uint16_t prev_scan_count_ = 0U; // compte brut du scan précédent (lissage)
    bool scanning_ = false;
    bool draining_ = false;
    bool ready_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_BLE_H
