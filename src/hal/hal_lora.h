#ifndef BLINDSTORM_HAL_LORA_H
#define BLINDSTORM_HAL_LORA_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/hal_status.h"

namespace bs::hal {

/// Compteurs de santé de la radio (diagnostic de banc).
struct LoraStats {
    uint32_t tx_done = 0U;      // IRQ TX_DONE confirmée
    uint32_t tx_timeout = 0U;   // aucune fin d'émission avant kLoraTxTimeoutMs
    uint32_t tx_rejected = 0U;  // BUSY bloqué ou startTransmit() en erreur
    uint32_t reinit = 0U;       // ré-initialisations tentées
};

/// SX1262 + PA KCT8103L : 915 MHz, SF10, SyncWord 0x12, 14 dBm max.
/// Émission et réception pilotées par DIO1 ; toutes les attentes BUSY sont bornées.
/// En cas de panne (init, BUSY, timeout TX), la radio est marquée hors service, le
/// PA coupé (CSD bas) et une ré-initialisation est retentée après kReinitBackoffMs.
/// En mode « écoute au repos » (Sonde et Passerelle), la radio repasse en réception
/// continue dès la fin de chaque émission ; une panne côté émission déclenche une
/// ré-initialisation immédiate (puis le délai habituel si elle échoue).
class LoraRadio {
public:
    static constexpr uint32_t kReinitBackoffMs = 5000U;

    /// À appeler avant begin() : réception continue hors émission.
    void setListenWhenIdle(bool on) noexcept { listen_when_idle_ = on; }
    HalStatus begin() noexcept;
    /// Démarre une émission asynchrone (quitte l'écoute si besoin). Faux si occupée,
    /// trop longue ou radio absente.
    bool send(const uint8_t* data, size_t len, uint32_t now_ms) noexcept;
    /// À appeler à chaque tour de loop() : termine l'émission (TX_DONE vs timeout),
    /// repasse en écoute si demandé et relance l'initialisation de la radio en panne.
    void poll(uint32_t now_ms) noexcept;
    bool ready() const noexcept { return ready_; }
    bool txBusy() const noexcept { return tx_busy_; }
    /// Vrai si une trame est en cours de réception (en-tête LoRa valide) ou reçue et
    /// pas encore lue : une émission la détruirait. Une lecture SPI (GetIrqStatus).
    bool rxInProgress() noexcept;
    const LoraStats& stats() const noexcept { return stats_; }
#if BS_DIAG_TEXT
    /// Code RadioLib de la dernière initialisation (0 = OK, 1 = non lancée).
    int16_t initCode() const noexcept { return init_code_; }
#endif
    /// Met la radio en écoute continue.
    bool startListening() noexcept;
    /// Balayage RF à la demande : SX1262 en veille (STDBY), PA coupé. Une émission
    /// encore en cours est interrompue. Ni émission, ni réception, ni ré-initialisation
    /// tant que la radio est suspendue.
    void suspend() noexcept;
    /// Fin de veille : réception continue relancée aussitôt (écoute au repos).
    void resume() noexcept;
    bool suspended() const noexcept { return suspended_; }
    /// Récupère une trame reçue (faux s'il n'y en a pas). Réarme l'écoute.
    /// `snr_qdb` : SNR du paquet en pas de 0,25 dB.
    bool receive(uint8_t* out, size_t cap, size_t& len, int16_t& rssi_dbm,
                 int8_t& snr_qdb) noexcept;

private:
    void paMode(bool tx) noexcept;
    void paEnable(bool on) noexcept;
    void markFault(uint32_t now_ms) noexcept;
    /// Panne côté émission : en écoute au repos, ré-initialisation dès le prochain poll().
    void markTxFault(uint32_t now_ms) noexcept;

    LoraStats stats_{};
    uint32_t tx_deadline_ms_ = 0U;
    uint32_t retry_ms_ = 0U;
    int16_t init_code_ = 1;
    bool ready_ = false;
    bool tx_busy_ = false;
    bool listening_ = false;
    bool listen_when_idle_ = false;
    bool suspended_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_LORA_H
