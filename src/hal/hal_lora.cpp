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

static_assert(bs::hw::kLoraTxDbmDefault <= 14, "TX power capped at 14 dBm");

SPIClass g_spi(HSPI);
Module g_module(bs::hw::kPinLoraCs, bs::hw::kPinLoraDio1, bs::hw::kPinLoraRst,
                bs::hw::kPinLoraBusy, g_spi);
SX1262 g_radio(&g_module);
volatile bool g_irq = false;

void IRAM_ATTR onDio1() {
    g_irq = true;
}
} // namespace

void LoraRadio::paMode(bool tx) noexcept {
    // KCT8103L : VFEM alimenté, CSD haut = actif, CTX haut = chaîne TX, bas = LNA RX.
    digitalWrite(bs::hw::kPinPaCtx, tx ? HIGH : LOW);
}

HalStatus LoraRadio::begin() noexcept {
#if BS_FEAT_LORA_SX1262
    pinMode(bs::hw::kPinPaVfem, OUTPUT);
    pinMode(bs::hw::kPinPaCsd, OUTPUT);
    pinMode(bs::hw::kPinPaCtx, OUTPUT);
    digitalWrite(bs::hw::kPinPaVfem, HIGH);
    digitalWrite(bs::hw::kPinPaCsd, HIGH);
    paMode(false);

    g_spi.begin(bs::hw::kPinLoraSck, bs::hw::kPinLoraMiso, bs::hw::kPinLoraMosi,
                bs::hw::kPinLoraCs);
    const int16_t st = g_radio.begin(bs::hw::kLoraFreqMhz, kBandwidthKhz, kSpreadingFactor,
                                     kCodingRate, kSyncWord, bs::hw::kLoraTxDbmDefault,
                                     kPreambleSymbols, kTcxoVolts, false);
#if BS_DIAG_TEXT
    init_code_ = st;
#endif
    if (st != RADIOLIB_ERR_NONE) {
        return HalStatus::BUS_ERR;
    }
    (void)g_radio.setDio2AsRfSwitch(true);
    (void)g_radio.setCRC(2U);
    g_radio.setDio1Action(onDio1);
    ready_ = true;
    return HalStatus::OK;
#else
    return HalStatus::DISABLED;
#endif
}

bool LoraRadio::send(const uint8_t* data, size_t len, uint32_t now_ms) noexcept {
    if (!ready_ || tx_busy_ || data == nullptr || len == 0U || len > bs::hw::kLoraMaxPayloadBytes) {
        return false;
    }
    paMode(true);
    g_irq = false;
    if (g_radio.startTransmit(const_cast<uint8_t*>(data), len) != RADIOLIB_ERR_NONE) {
        paMode(false);
        listening_ = false;
        return false;
    }
    tx_busy_ = true;
    listening_ = false;
    tx_deadline_ms_ = now_ms + bs::hw::kLoraTxTimeoutMs;
    return true;
}

void LoraRadio::poll(uint32_t now_ms) noexcept {
    if (!tx_busy_) {
        return;
    }
    const bool timeout = static_cast<int32_t>(now_ms - tx_deadline_ms_) >= 0;
    if (g_irq || timeout) {
        g_irq = false;
        (void)g_radio.finishTransmit(); // repasse en veille
        paMode(false);
        tx_busy_ = false;
    }
}

bool LoraRadio::startListening() noexcept {
    if (!ready_ || tx_busy_) {
        return false;
    }
    paMode(false);
    g_irq = false;
    listening_ = g_radio.startReceive() == RADIOLIB_ERR_NONE;
    return listening_;
}

bool LoraRadio::receive(uint8_t* out, size_t cap, size_t& len, int16_t& rssi_dbm) noexcept {
    if (!ready_ || tx_busy_) {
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
    }
    listening_ = false; // réarmement au prochain appel
    (void)startListening();
    return ok;
}

} // namespace bs::hal
