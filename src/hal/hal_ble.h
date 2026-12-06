#ifndef BLINDSTORM_HAL_BLE_H
#define BLINDSTORM_HAL_BLE_H

#include <stdint.h>

#include "core/hal_status.h"
#include "core/rf_scan_core.h"

namespace bs::hal {

/// Repérage RF passif : scan BLE passif court, lancé en tâche de fond toutes les
/// kBleScanPeriodMs. Strictement borné : arrêt forcé après kBleScanWindowMs ou dès
/// kBleMaxResults appareils uniques. Seuls les appareils proches (RSSI >= kBleRssiMinDbm)
/// sont comptés. Vie privée : les adresses ne sont jamais copiées, seul leur hachage
/// FNV-1a (core::BleScanTally, table statique) reste en RAM le temps du scan, puis
/// est effacé (memset) ; seul le nombre sort de ce module.
///
/// Balayage RF à la demande : pausePeriodic() arrête un scan périodique en cours
/// (sans résultat), startDedicated() lance un scan passif de durée donnée, puis
/// pollDedicated() rend total, proches (>= -68 dBm) et RSSI max une fois la pile
/// drainée (clearResults() >= kRfScanBleDrainMs après l'arrêt).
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
    bool ready() const noexcept { return ready_; }
    /// Vrai quand un scan vient de se terminer ; `count` = maximum des appareils proches
    /// uniques vus sur les deux derniers scans (lissage contre les annonces intermittentes).
    /// `allow_start` = faux pendant le chemin critique (TX LoRa, trame en attente) :
    /// aucun nouveau scan n'est alors lancé. Sans effet pendant un balayage à la demande.
    bool poll(uint32_t now_ms, bool allow_start, uint16_t& count) noexcept;

    /// Met en pause le scan périodique (un scan en cours est arrêté, sans résultat).
    /// Vrai quand la pile est au repos (ni scan ni drainage).
    bool pausePeriodic(uint32_t now_ms) noexcept;
    /// Reprend le scan périodique ; prochain scan après kBleScanPeriodMs.
    void resumePeriodic(uint32_t now_ms) noexcept;
    /// Lance le scan dédié (pile au repos requise). Faux si la pile BLE est absente.
    bool startDedicated(uint32_t now_ms, uint32_t window_ms) noexcept;
    /// Vrai une fois le scan dédié terminé ET la pile drainée ; `out` est alors rempli.
    bool pollDedicated(uint32_t now_ms, bs::core::RfDeviceStats& out) noexcept;
    /// Arrêt d'urgence du scan dédié (garde-fou) : stop, clearResults, effacement.
    void abortDedicated() noexcept;

private:
    bool drainDone(uint32_t now_ms) noexcept;

    uint32_t next_scan_ms_ = 0U;
    uint32_t scan_end_ms_ = 0U;
    uint32_t drain_until_ms_ = 0U;
    uint16_t prev_scan_count_ = 0U; // compte brut du scan précédent (lissage)
    bs::core::RfDeviceStats dedicated_{};
    bool scanning_ = false;
    bool draining_ = false;
    bool dedicated_mode_ = false;
    bool paused_ = false;
    bool ready_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_BLE_H
