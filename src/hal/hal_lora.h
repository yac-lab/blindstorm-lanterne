#ifndef BLINDSTORM_HAL_LORA_H
#define BLINDSTORM_HAL_LORA_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"

namespace bs::hal {

/// SX1262 + PA KCT8103L : 915 MHz, SF10, SyncWord 0x12, 14 dBm max.
/// Émission et réception pilotées par DIO1 (aucune attente bloquante).
class LoraRadio {
public:
    HalStatus begin() noexcept;
    /// Démarre une émission asynchrone. Faux si occupée, trop longue ou radio absente.
    bool send(const uint8_t* data, size_t len, uint32_t now_ms) noexcept;
    /// À appeler à chaque tour de loop() : termine l'émission, gère le délai max.
    void poll(uint32_t now_ms) noexcept;
    bool txBusy() const noexcept { return tx_busy_; }
#if BS_DIAG_TEXT
    /// Code RadioLib de begin() (0 = OK, 1 = initialisation non lancée).
    int16_t initCode() const noexcept { return init_code_; }
#endif
    /// Passerelle : met la radio en écoute continue.
    bool startListening() noexcept;
    /// Récupère une trame reçue (faux s'il n'y en a pas). Réarme l'écoute.
    bool receive(uint8_t* out, size_t cap, size_t& len, int16_t& rssi_dbm) noexcept;

private:
    void paMode(bool tx) noexcept;

    uint32_t tx_deadline_ms_ = 0U;
#if BS_DIAG_TEXT
    int16_t init_code_ = 1;
#endif
    bool ready_ = false;
    bool tx_busy_ = false;
    bool listening_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_LORA_H
