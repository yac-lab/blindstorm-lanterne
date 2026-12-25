#ifndef BLINDSTORM_CORE_LORA_RECOVERY_H
#define BLINDSTORM_CORE_LORA_RECOVERY_H

#include <stdint.h>

namespace bs::core {

// ============================================================================
// Reprise de la radio LoRa — logique pure (zéro HAL, zéro heap), appliquée par
// hal/hal_lora.cpp.
//
// Une mise en réception refusée est retentée au tour de boucle suivant. Au bout de
// kRxFailuresMax échecs consécutifs, la puce est ré-initialisée ; au bout de
// kRxFailuresMax échecs de plus, la panne est déclarée. Chaque panne impose une pause, qui
// double jusqu'à kFaultPauseMaxMs. Seule une réception réellement établie efface tout :
// une initialisation réussie ne prouve pas que la radio écoute.
// ============================================================================

/// Suite à donner à une mise en réception refusée.
enum class LoraRxAction : uint8_t {
    Retry = 0,  // nouvel essai au tour suivant
    Reinit = 1, // ré-initialiser la puce tout de suite
    Fault = 2,  // panne : radio hors service pendant nextPauseMs()
};

class LoraRecovery {
public:
    static constexpr uint8_t kRxFailuresMax = 5U;
    static constexpr uint32_t kFaultPauseMs = 5000U;
    static constexpr uint32_t kFaultPauseMaxMs = 60000U;

    /// Réception établie.
    void noteListening() noexcept { *this = LoraRecovery{}; }

    /// Mise en réception refusée.
    LoraRxAction noteRxFailure() noexcept {
        if (rx_failures_ < 2U * kRxFailuresMax) {
            ++rx_failures_;
        }
        if (rx_failures_ == kRxFailuresMax) {
            return LoraRxAction::Reinit;
        }
        return (rx_failures_ < 2U * kRxFailuresMax) ? LoraRxAction::Retry : LoraRxAction::Fault;
    }

    /// Panne déclarée : durée avant la prochaine ré-initialisation.
    uint32_t nextPauseMs() noexcept {
        const uint32_t pause_ms = pause_ms_;
        pause_ms_ = (pause_ms_ >= kFaultPauseMaxMs / 2U) ? kFaultPauseMaxMs : pause_ms_ * 2U;
        return pause_ms;
    }

private:
    uint32_t pause_ms_ = kFaultPauseMs;
    uint8_t rx_failures_ = 0U;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_LORA_RECOVERY_H
