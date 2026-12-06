#ifndef BLINDSTORM_CONFIG_H
#define BLINDSTORM_CONFIG_H

#include <stdint.h>

// ============================================================================
// 1. Node roles
// ============================================================================
#define BS_ROLE_PROBE   1
#define BS_ROLE_GATEWAY 2

#ifndef BS_NODE_ROLE
#define BS_NODE_ROLE BS_ROLE_PROBE
#endif

static_assert((BS_NODE_ROLE == BS_ROLE_PROBE) || (BS_NODE_ROLE == BS_ROLE_GATEWAY),
              "BS_NODE_ROLE must be BS_ROLE_PROBE (1) or BS_ROLE_GATEWAY (2)");

// Nous activons le diagnostic texte USB avec l’environnement probe_diag.
#ifndef BS_DIAG_TEXT
#define BS_DIAG_TEXT 0
#endif

static_assert(BS_DIAG_TEXT == 0 || (BS_DIAG_TEXT == 1 && BS_NODE_ROLE == BS_ROLE_PROBE),
              "BS_DIAG_TEXT=1 requires the probe role");

// Nous recopions les octets bruts du LD2420 sur l'USB avec l'environnement probe_rawradar.
#ifndef BS_RADAR_RAW_USB
#define BS_RADAR_RAW_USB 0
#endif

static_assert(BS_RADAR_RAW_USB == 0 || (BS_RADAR_RAW_USB == 1 && BS_NODE_ROLE == BS_ROLE_PROBE),
              "BS_RADAR_RAW_USB=1 requires the probe role");
static_assert(!(BS_RADAR_RAW_USB && BS_DIAG_TEXT),
              "BS_RADAR_RAW_USB and BS_DIAG_TEXT both claim the USB port");

// ============================================================================
// 2. Hardware feature flags (0 = disabled, 1 = enabled)
// ============================================================================
// Software OLED off via 0xAE while keeping Vext powered (BS_VEXT_CUT_ALLOWED == 0).
#ifndef BS_FEAT_OLED
#define BS_FEAT_OLED 0
#endif

// Keep Vext powered until hardware checks confirm Vext does not cut KCT8103L PA.
// When BS_FEAT_OLED == 0 and BS_VEXT_CUT_ALLOWED == 0, turn off display via 0xAE.
#ifndef BS_VEXT_CUT_ALLOWED
#define BS_VEXT_CUT_ALLOWED 0
#endif

#ifndef BS_FEAT_LORA_SX1262
#define BS_FEAT_LORA_SX1262 1
#endif

#if BS_NODE_ROLE == BS_ROLE_PROBE
#ifndef BS_FEAT_RADAR_LD2420
#define BS_FEAT_RADAR_LD2420 1
#endif

#ifndef BS_FEAT_IMU_MPU6050
#define BS_FEAT_IMU_MPU6050 1
#endif

#ifndef BS_FEAT_PIEZO_ADC
#define BS_FEAT_PIEZO_ADC 1
#endif

#ifndef BS_FEAT_VBAT_ADC
#define BS_FEAT_VBAT_ADC 0
#endif
#else
#ifndef BS_FEAT_RADAR_LD2420
#define BS_FEAT_RADAR_LD2420 0
#endif

#ifndef BS_FEAT_IMU_MPU6050
#define BS_FEAT_IMU_MPU6050 0
#endif

#ifndef BS_FEAT_PIEZO_ADC
#define BS_FEAT_PIEZO_ADC 0
#endif

#ifndef BS_FEAT_VBAT_ADC
#define BS_FEAT_VBAT_ADC 0
#endif
#endif

static_assert(BS_RADAR_RAW_USB == 0 || BS_FEAT_RADAR_LD2420 == 1,
              "BS_RADAR_RAW_USB=1 requires BS_FEAT_RADAR_LD2420=1");

// Post-hackathon roadmap (v2): disabled.
#ifndef BS_FEAT_TOF_VL53L1X
#define BS_FEAT_TOF_VL53L1X 0
#endif

#ifndef BS_FEAT_OPAMP_LMC6482
#define BS_FEAT_OPAMP_LMC6482 0
#endif

// ============================================================================
// 3. Transport & RF mode flags
// ============================================================================
#if BS_NODE_ROLE == BS_ROLE_PROBE
#ifndef BS_FEAT_WIFI_SOFTAP_UDP
#define BS_FEAT_WIFI_SOFTAP_UDP 0
#endif

// Passive BLE scan only (WIFI_OFF): 1.5 s every 10 s, RSSI >= -85 dBm, count = max of the
// last 2 scans, never started while LoRa TX is busy or a frame is pending.
// See docs/hw/rf-passive-scan.md.
#ifndef BS_FEAT_RF_PASSIVE_SCAN
#define BS_FEAT_RF_PASSIVE_SCAN 1
#endif
#else
#ifndef BS_FEAT_WIFI_SOFTAP_UDP
#define BS_FEAT_WIFI_SOFTAP_UDP 0
#endif

#ifndef BS_FEAT_RF_PASSIVE_SCAN
#define BS_FEAT_RF_PASSIVE_SCAN 0
#endif
#endif

// ============================================================================
// 4. Pin assignments — Heltec WiFi LoRa 32 V4 (HTIT-WB32LAF V4.3)
//    Keep synchronized with docs/hw/pinmap.md
// ============================================================================
namespace bs::hw {

inline constexpr int8_t kPinUnassigned = -1;

/// Return true when a GPIO constant designates a wired pin (>= 0).
constexpr bool isPinAssigned(int8_t pin) noexcept {
    return pin >= 0;
}

// Internal LoRa SX1262 SPI & control
inline constexpr int8_t kPinLoraCs    = 8;
inline constexpr int8_t kPinLoraSck   = 9;
inline constexpr int8_t kPinLoraMosi  = 10;
inline constexpr int8_t kPinLoraMiso  = 11;
inline constexpr int8_t kPinLoraRst   = 12;
inline constexpr int8_t kPinLoraBusy  = 13; // SX1262 BUSY (DIO2 internal RF switch)
inline constexpr int8_t kPinLoraDio1  = 14;

// Internal PA / FEM KCT8103L (V4.3) — strictly reserved.
// NOTE: RadioLib ignores Heltec SDK macros (USE_KCT8103L_PA / REGION_US915).
// src/hal/ must drive kPinPaCsd (GPIO2), kPinPaCtx (GPIO5), and kPinPaVfem (GPIO7)
// explicitly alongside SX1262 DIO2 RF switch control.
inline constexpr int8_t kPinPaCsd     = 2;
inline constexpr int8_t kPinPaCtx     = 5;
inline constexpr int8_t kPinPaVfem    = 7;

// Internal OLED (Wire @ 0x3C) & power / battery monitoring
// Wake sequence (confirmed on V4.3 #2): drive kPinVextCtrl (GPIO36) LOW,
// wait 80-100 ms (kOledVextSettleMs) + pulse kPinOledRst (GPIO21) before first 0x3C I2C ping.
inline constexpr int8_t kPinOledSda   = 17;
inline constexpr int8_t kPinOledScl   = 18;
inline constexpr int8_t kPinOledRst   = 21;
inline constexpr int8_t kPinVbatAdc   = 1;
inline constexpr int8_t kPinAdcCtrl   = 37;
inline constexpr int8_t kPinLed       = 35;
inline constexpr int8_t kPinBtnPrg    = 0;
inline constexpr int8_t kPinVextCtrl  = 36; // Confirmed Vext rail control (active LOW; keep ON while BS_VEXT_CUT_ALLOWED == 0)
inline constexpr int8_t kPinVextAlt   = 40; // Reserved header pin (inactive for Vext on V4.3 #2, keep reserved)
inline constexpr int8_t kPinGnssEn    = 34; // Reserved internal GNSS header enable — leave free

// External Probe sensors (see docs/hw/pinmap.md)
inline constexpr int8_t kPinPiezoAdc    = 4;  // ADC1_CH3
inline constexpr int8_t kPinPiezoAuxAdc = 6;  // ADC1_CH5 (reserve)
inline constexpr int8_t kPinSensSda     = 47; // Wire1 SDA
inline constexpr int8_t kPinSensScl     = 48; // Wire1 SCL
inline constexpr int8_t kPinRadarRx     = 41; // UART1 RX <- LD2420 OT1
inline constexpr int8_t kPinRadarTx     = 42; // UART1 TX -> LD2420 RX
inline constexpr int8_t kPinRadarOut    = 38; // GPIO IN  <- LD2420 OT2
inline constexpr int8_t kPinTofXshut    = 39; // Reserved for VL53L1X SHUT
inline constexpr int8_t kPinMpuInt      = kPinUnassigned; // Optional polling mode (-1)
inline constexpr int8_t kPinTofInt      = kPinUnassigned; // Optional polling mode (-1)

// ============================================================================
// 5. Sampling, timeouts, RF & network constants
// ============================================================================
inline constexpr uint32_t kPiezoSampleHz        = 8000U;
inline constexpr uint16_t kPiezoWindowSamples   = 256U; // 32 ms @ 8 kHz
inline constexpr uint32_t kImuPollHz            = 100U;
inline constexpr uint32_t kI2cFreqHz            = 400000U;
inline constexpr uint32_t kI2cTimeoutMs         = 2U;
inline constexpr uint8_t  kMpu6050I2cAddr       = 0x68U;
inline constexpr uint8_t  kVl53l1xI2cAddr       = 0x29U;
inline constexpr bool     kVextActiveLow        = true;  // GPIO36 LOW powers Vext (confirmed on V4.3 #2)
inline constexpr uint8_t  kOledI2cAddr          = 0x3CU; // Confirmed SSD1306/SSD1315 128x64 I2C address
inline constexpr uint32_t kOledVextSettleMs     = 100U;  // 80-100 ms settle + RST pulse before first 0x3C ping

inline constexpr uint32_t kRadarBaud            = 115200U; // V2.1 default (check 256000)
inline constexpr uint32_t kRadarOt2PollHz       = 20U;
inline constexpr uint32_t kRadarSignalTimeoutMs = 3000U;
inline constexpr uint16_t kRadarMaxRangeCm      = 1200U;
inline constexpr uint32_t kUartTimeoutMs        = 5U;
inline constexpr uint32_t kTofPollHz            = 20U;

// LoRa 915 MHz (ITU Region 2 / Haiti)
inline constexpr float    kLoraFreqMhz          = 915.0F;
inline constexpr uint8_t  kLoraMaxPayloadBytes  = 32U;
inline constexpr int8_t   kLoraTxDbmDefault     = 14; // Safe bench-test initial power
inline constexpr uint32_t kLoraHeartbeatMs      = 2000U;
inline constexpr uint32_t kLoraAlertCooldownMs  = 500U;
inline constexpr uint32_t kLoraTxTimeoutMs      = 1500U;
inline constexpr uint32_t kLoraPendingTtlMs     = 1500U; // trame LoRa en attente expirée au-delà
// Tampon radio (émission/réception) : Trame d'alerte (24 o) ou message tactique (<= 55 o,
// ~660 ms d'émission en SF10/125 kHz, sous kLoraTxTimeoutMs).
inline constexpr uint8_t  kLoraRadioMaxPayloadBytes = 64U;

// Messagerie tactique (téléphone USB-OTG -> Sonde -> LoRa -> Passerelle -> Station)
inline constexpr uint32_t kTacticalRepeatMs     = 400U;   // répétition après le départ TX initial
inline constexpr uint32_t kTacticalTtlMs        = 15000U; // message jamais émis au-delà
inline constexpr uint32_t kTacticalLineIdleMs   = 1000U;  // ligne USB incomplète abandonnée
inline constexpr uint8_t  kSerialCmdRxBudget    = 64U;    // octets USB lus au plus par tour de loop()

// Sens retour (Station -> Passerelle -> LoRa -> Sonde -> téléphone USB-OTG, trame FE 4E)
inline constexpr uint32_t kTacticalDownRepeatMs = 700U;   // Passerelle : répétition après le départ TX initial
inline constexpr uint32_t kTacticalDedupMs      = 5000U;  // Sonde : même msg_seq ignoré pendant 5 s

// Partage du canal LoRa semi-duplex (sans ACK radio) entre Sonde et Passerelle.
// En alerte, la Sonde émet toutes les ~500 ms (~370 ms d'antenne) : sans tour de parole,
// une trame FE 4E (450..660 ms) n'atteindrait presque jamais la Sonde.
inline constexpr uint32_t kLoraHeaderAirtimeMs  = 170U;   // préambule 12,25 + en-tête 8 symboles (SF10/125 kHz)
inline constexpr uint32_t kLoraListenAfterTxMs  = 250U;   // Sonde : écoute garantie après chaque fin d'émission
inline constexpr uint32_t kLoraRxGuardMaxMs     = 900U;   // émission reportée au plus pendant une réception en cours
inline constexpr uint32_t kLoraDownSyncWindowMs = 40U;    // Passerelle : envoi initial juste après une trame Sonde
inline constexpr uint32_t kLoraDownSyncMaxWaitMs = 2500U; // Sonde muette : envoi initial sans attendre au-delà

// Balayage RF passif à la demande (BLE puis Wi-Fi 2,4 GHz promiscuous, jamais en même
// temps). Déclenché par « SCAN_RF[:FAST|:FULL] » sur l'USB-OTG ou par une trame FE 50 du QG ;
// bilan FE 4F (16 o) sur l'USB-OTG et en LoRa (voir core/rf_scan_frame.h).
inline constexpr uint32_t kRfScanCooldownMs      = 10000U; // nouvelle demande ignorée après un balayage
inline constexpr uint32_t kRfScanRadioWaitMaxMs  = 1000U;  // attente max de la fin d'un TX LoRa
inline constexpr uint32_t kRfScanBleFastMs       = 3500U;  // scan BLE dédié, mode rapide
inline constexpr uint32_t kRfScanBleFullMs       = 4000U;  // scan BLE dédié, mode complet
inline constexpr uint32_t kRfScanBleDrainMs      = 150U;   // pile BLE au repos avant le Wi-Fi
inline constexpr uint32_t kRfScanMaxDurationMs   = 30000U; // garde-fou : balayage interrompu au-delà
inline constexpr uint32_t kRfScanResultRepeatMs  = 400U;   // Sonde : 2e émission LoRa du bilan
inline constexpr uint32_t kRfScanCmdRepeatMs     = 700U;   // Passerelle : 2e émission LoRa de FE 50
inline constexpr uint32_t kRfScanCmdDedupMs      = 5000U;  // Sonde : même cmd_seq ignoré pendant 5 s
inline constexpr uint32_t kRfScanUsbRetryMs      = 2000U;  // bilan USB réessayé si le tampon est plein

// Wi-Fi SoftAP UDP (100% offline local telemetry stream)
inline constexpr char     kWifiApSsid[]         = "BlindStorm-Probe";
inline constexpr uint8_t  kWifiApChannel        = 6U;
inline constexpr uint16_t kWifiUdpPort          = 4210U;
inline constexpr uint16_t kUdpMaxPacketBytes    = 256U;

} // namespace bs::hw

static_assert((bs::hw::kPiezoWindowSamples & (bs::hw::kPiezoWindowSamples - 1U)) == 0U,
              "kPiezoWindowSamples must be a power of 2");
static_assert(bs::hw::kLoraMaxPayloadBytes <= 32U,
              "LoRa alert payload must remain <= 32 bytes");
static_assert(bs::hw::kLoraRadioMaxPayloadBytes >= bs::hw::kLoraMaxPayloadBytes,
              "LoRa radio buffer must hold an alert payload");
static_assert(bs::hw::kTacticalRepeatMs < bs::hw::kTacticalTtlMs,
              "Tactical repeat must happen before the message expires");
static_assert(bs::hw::kTacticalDownRepeatMs < bs::hw::kTacticalTtlMs,
              "Downlink repeat must happen before the message expires");
static_assert(bs::hw::kLoraDownSyncWindowMs + bs::hw::kLoraHeaderAirtimeMs < bs::hw::kLoraListenAfterTxMs,
              "Downlink header must reach the Probe inside its post-TX listen window");
static_assert(bs::hw::kLoraListenAfterTxMs + bs::hw::kLoraRxGuardMaxMs < bs::hw::kLoraPendingTtlMs,
              "A deferred alert frame must never expire because of turn-taking alone");
static_assert(bs::hw::kLoraRxGuardMaxMs > 660U,
              "RX guard must cover the longest tactical frame (55 bytes, ~660 ms in SF10)");
static_assert(bs::hw::kRfScanBleFullMs + bs::hw::kRfScanBleDrainMs + 15400U + 2000U <
                  bs::hw::kRfScanMaxDurationMs,
              "Full RF scan (BLE + 11 Wi-Fi channels + init) must end before the safety cap");
static_assert(bs::hw::kRfScanResultRepeatMs < bs::hw::kTacticalTtlMs &&
                  bs::hw::kRfScanCmdRepeatMs < bs::hw::kTacticalTtlMs,
              "RF scan repeats must happen before the queued frame expires");
static_assert((bs::hw::kLoraTxDbmDefault >= -9) && (bs::hw::kLoraTxDbmDefault <= 28),
              "LoRa TX power out of valid bounds");
static_assert(bs::hw::kRadarSignalTimeoutMs > 0U,
              "kRadarSignalTimeoutMs must be strictly positive");
static_assert(bs::hw::kRadarMaxRangeCm >= 800U,
              "kRadarMaxRangeCm must cover at least 800 cm");

#endif // BLINDSTORM_CONFIG_H
