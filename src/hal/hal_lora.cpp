#include "hal/hal_lora.h"

#include <Arduino.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcpp" // avertissement RadioLib sur USB CDC
#include <RadioLib.h>
#pragma GCC diagnostic pop
#include <SPI.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

namespace {
constexpr float kBandwidthKhz = 125.0F;
constexpr uint8_t kSpreadingFactor = 10U;
constexpr uint8_t kCodingRate = 5U;      // 4/5
constexpr uint8_t kSyncWord = 0x12U;     // réseau privé
constexpr uint16_t kPreambleSymbols = 8U;
constexpr float kTcxoVolts = 1.8F;       // TCXO du SX1262 Heltec
constexpr uint32_t kBusyWaitUs = 2000U;  // attente BUSY bornée avant une commande
constexpr uint32_t kSpiGpioTimeoutMs = 20U; // attentes BUSY internes à RadioLib
constexpr uint32_t kReinitBackoffMaxMs = 60000U;

static_assert(bs::hw::kLoraTxDbmDefault <= 14, "TX power capped at 14 dBm");

SPIClass g_spi(HSPI);
Module g_module(bs::hw::kPinLoraCs, bs::hw::kPinLoraDio1, bs::hw::kPinLoraRst,
                bs::hw::kPinLoraBusy, g_spi);
SX1262 g_radio(&g_module);
volatile bool g_irq = false;
uint32_t g_backoff_ms = LoraRadio::kReinitBackoffMs;
bool g_hw_ready = false; // broches PA et bus SPI configurés une seule fois

void IRAM_ATTR onDio1() {
    g_irq = true;
}

// Attente active bornée (<= kBusyWaitUs) de BUSY bas : jamais de blocage illimité.
bool waitBusyLow() noexcept {
    const uint32_t t0 = micros();
    while (digitalRead(bs::hw::kPinLoraBusy) == HIGH) {
        if ((micros() - t0) >= kBusyWaitUs) {
            return false;
        }
    }
    return true;
}
} // namespace

void LoraRadio::paMode(bool tx) noexcept {
    // KCT8103L : VFEM alimenté, CSD haut = actif, CTX haut = chaîne TX, bas = LNA RX.
    digitalWrite(bs::hw::kPinPaCtx, tx ? HIGH : LOW);
}

void LoraRadio::paEnable(bool on) noexcept {
    digitalWrite(bs::hw::kPinPaCsd, on ? HIGH : LOW);
}

void LoraRadio::markFault(uint32_t now_ms) noexcept {
    paMode(false);
    paEnable(false); // PA coupé tant que la radio est hors service
    ready_ = false;
    tx_busy_ = false;
    listening_ = false;
    g_irq = false;
    retry_ms_ = now_ms + g_backoff_ms;
    g_backoff_ms = (g_backoff_ms >= kReinitBackoffMaxMs / 2U) ? kReinitBackoffMaxMs
                                                               : g_backoff_ms * 2U;
}

void LoraRadio::markTxFault(uint32_t now_ms) noexcept {
    markFault(now_ms);
    if (listen_when_idle_) {
        // Jamais sourde après un échec d'émission : remise à zéro de la puce et retour
        // en écoute dès le prochain poll() ; un nouvel échec reprend le délai croissant.
        retry_ms_ = now_ms;
    }
}

HalStatus LoraRadio::begin() noexcept {
#if BS_FEAT_LORA_SX1262
    if (!g_hw_ready) {
        pinMode(bs::hw::kPinPaVfem, OUTPUT);
        pinMode(bs::hw::kPinPaCsd, OUTPUT);
        pinMode(bs::hw::kPinPaCtx, OUTPUT);
        digitalWrite(bs::hw::kPinPaVfem, HIGH);
        g_spi.begin(bs::hw::kPinLoraSck, bs::hw::kPinLoraMiso, bs::hw::kPinLoraMosi,
                    bs::hw::kPinLoraCs);
        g_module.spiConfig.timeout = kSpiGpioTimeoutMs;
        g_hw_ready = true;
    }
    ready_ = false;
    tx_busy_ = false;
    listening_ = false;
    paEnable(true);
    paMode(false);

    int16_t st = g_radio.begin(bs::hw::kLoraFreqMhz, kBandwidthKhz, kSpreadingFactor,
                               kCodingRate, kSyncWord, bs::hw::kLoraTxDbmDefault,
                               kPreambleSymbols, kTcxoVolts, false);
    if (st == RADIOLIB_ERR_NONE) {
        st = g_radio.setDio2AsRfSwitch(true);
    }
    if (st == RADIOLIB_ERR_NONE) {
        st = g_radio.setCRC(2U);
    }
    init_code_ = st;
    if (st != RADIOLIB_ERR_NONE) {
        markFault(millis());
        return HalStatus::BUS_ERR;
    }
    g_irq = false;
    g_radio.setDio1Action(onDio1);
    g_backoff_ms = kReinitBackoffMs;
    ready_ = true;
    if (listen_when_idle_) {
        (void)startListening(); // en cas d'échec, markFault() reprogramme la tentative
    }
    return ready_ ? HalStatus::OK : HalStatus::BUS_ERR;
#else
    return HalStatus::DISABLED;
#endif
}

bool LoraRadio::send(const uint8_t* data, size_t len, uint32_t now_ms) noexcept {
    if (suspended_ || !ready_ || tx_busy_ || data == nullptr || len == 0U ||
        len > bs::hw::kLoraRadioMaxPayloadBytes) {
        return false;
    }
    if (!waitBusyLow()) {
        ++stats_.tx_rejected;
        markTxFault(now_ms); // SX1262 figé : ré-initialisation
        return false;
    }
    if (listening_) {
        // RadioLib ne quitte pas la réception avant d'écrire le tampon d'émission :
        // SetPacketParams/WriteBuffer exigent le mode STDBY.
        listening_ = false;
        if (g_radio.standby() != RADIOLIB_ERR_NONE) {
            ++stats_.tx_rejected;
            markTxFault(now_ms);
            return false;
        }
    }
    paEnable(true);
    paMode(true);
    g_irq = false;
    if (g_radio.startTransmit(const_cast<uint8_t*>(data), len) != RADIOLIB_ERR_NONE) {
        ++stats_.tx_rejected;
        markTxFault(now_ms);
        return false;
    }
    tx_busy_ = true;
    listening_ = false;
    tx_deadline_ms_ = now_ms + bs::hw::kLoraTxTimeoutMs;
    return true;
}

void LoraRadio::poll(uint32_t now_ms) noexcept {
    if (suspended_) {
        return; // veille imposée par le balayage RF : aucune ré-initialisation
    }
#if BS_FEAT_LORA_SX1262
    if (!ready_) {
        if (static_cast<int32_t>(now_ms - retry_ms_) >= 0) {
            ++stats_.reinit;
            (void)begin(); // échec : markFault() reprogramme ; succès : écoute relancée
        }
        return;
    }
#endif
    if (!tx_busy_) {
        return;
    }
    if (g_irq) {
        g_irq = false;
        const uint32_t irq = g_radio.getIrqFlags();
        if ((irq & RADIOLIB_SX126X_IRQ_TX_DONE) != 0U) {
            (void)g_radio.finishTransmit(); // efface les IRQ, repasse en veille
            paMode(false);
            tx_busy_ = false;
            ++stats_.tx_done;
            if (listen_when_idle_) {
                (void)startListening(); // aussitôt en réception continue
            }
            return;
        }
        // IRQ parasite (pas TX_DONE) : nous attendons la vraie fin ou le délai max.
    }
    if (static_cast<int32_t>(now_ms - tx_deadline_ms_) >= 0) {
        ++stats_.tx_timeout;
        (void)g_radio.finishTransmit();
        markTxFault(now_ms); // pas de TX_DONE : la radio est réinitialisée
    }
}

bool LoraRadio::rxInProgress() noexcept {
    if (suspended_ || !ready_ || tx_busy_ || !listening_) {
        return false;
    }
    if (g_irq) {
        return true; // RX_DONE : trame complète pas encore lue par receive()
    }
    // HEADER_VALID fait partie des IRQ actives de startReceive() (non routée sur DIO1) ;
    // elle reste levée jusqu'à readData()/startReceive() qui effacent les drapeaux.
    return (g_radio.getIrqFlags() & RADIOLIB_SX126X_IRQ_HEADER_VALID) != 0U;
}

bool LoraRadio::startListening() noexcept {
    if (suspended_ || !ready_ || tx_busy_) {
        return false;
    }
    if (!waitBusyLow()) {
        markFault(millis());
        return false;
    }
    paEnable(true);
    paMode(false);
    g_irq = false;
    listening_ = g_radio.startReceive() == RADIOLIB_ERR_NONE;
    return listening_;
}

bool LoraRadio::receive(uint8_t* out, size_t cap, size_t& len, int16_t& rssi_dbm,
                        int8_t& snr_qdb) noexcept {
    if (suspended_ || !ready_ || tx_busy_) {
        return false;
    }
    if (!listening_) {
        (void)startListening();
        return false;
    }
    if (!g_irq) {
        return false;
    }
    g_irq = false;
    const size_t n = g_radio.getPacketLength();
    bool ok = false;
    if (n > 0U && n <= cap) {
        ok = g_radio.readData(out, n) == RADIOLIB_ERR_NONE;
        len = n;
        rssi_dbm = static_cast<int16_t>(g_radio.getRSSI());
        // SNR en quarts de dB (résolution native du SX1262), arrondi et saturé sur int8.
        float snr_q = g_radio.getSNR() * 4.0F;
        snr_q += (snr_q >= 0.0F) ? 0.5F : -0.5F;
        snr_q = (snr_q > 127.0F) ? 127.0F : ((snr_q < -128.0F) ? -128.0F : snr_q);
        snr_qdb = static_cast<int8_t>(snr_q);
    }
    listening_ = false; // réarmement au prochain appel
    (void)startListening();
    return ok;
}

void LoraRadio::suspend() noexcept {
    if (suspended_) {
        return;
    }
    suspended_ = true;
    if (ready_ && waitBusyLow()) {
        // STDBY interrompt aussi une émission en cours (TX abandonnée, jamais bloquée).
        (void)g_radio.standby();
    }
    g_irq = false;
    tx_busy_ = false;
    listening_ = false;
    paMode(false);
    paEnable(false); // KCT8103L coupé pendant le balayage (courant OTG)
}

void LoraRadio::resume() noexcept {
    if (!suspended_) {
        return;
    }
    suspended_ = false;
    if (ready_ && listen_when_idle_) {
        (void)startListening(); // PA réactivé, réception continue ; échec -> markFault()
    }
}

} // namespace bs::hal
