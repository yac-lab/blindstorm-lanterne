#include <Arduino.h>
#include <string.h>

#include "config.h"
#include "core/alert_frame.h"
#include "core/ld2420_bootstrap.h"
#include "core/probe_engine.h"
#include "hal/hal_board.h"
#include "hal/hal_lora.h"
#if BS_DIAG_TEXT
#include "diag_text.h"
#endif

#if BS_NODE_ROLE == BS_ROLE_PROBE
#include "hal/hal_ble.h"
#include "hal/hal_imu.h"
#include "hal/hal_piezo.h"
#include "hal/hal_radar.h"
#endif

// Flux USB Serial : uniquement des Trames d'alerte binaires de 24 octets
// (aucun log texte, pour ne pas corrompre station/main.py --mode serial).
// Exception : env `probe_diag` (-DBS_DIAG_TEXT=1) = lignes texte de diagnostic, sans binaire.
// Exception : env `probe_rawradar` (-DBS_RADAR_RAW_USB=1) = octets bruts du LD2420, sans
// Trame d'alerte (collecte terrain via station/tools/collect_field.py).

namespace {

bs::hal::LoraRadio g_lora;
#if BS_DIAG_TEXT
bs::diag::DiagText g_diag;
#elif BS_RADAR_RAW_USB
uint32_t g_raw_usb_dropped = 0U; // octets radar jetés (tampon USB plein ou hôte absent)
#else
uint32_t g_usb_skipped = 0U; // trames USB non écrites en entier (hôte lent ou absent)
#endif

void mirrorToUsb(const uint8_t* frame) {
#if BS_DIAG_TEXT
    (void)frame; // flux binaire coupé : la ligne texte occupe le port série
#elif BS_RADAR_RAW_USB
    (void)frame; // flux AlertFrame coupé : les octets bruts du LD2420 occupent le port série
#else
    constexpr size_t kLen = bs::core::kAlertFrameSize;
    if (Serial.availableForWrite() < static_cast<int>(kLen) || Serial.write(frame, kLen) < kLen) {
        ++g_usb_skipped;
    }
#endif
}

#if BS_NODE_ROLE == BS_ROLE_PROBE

bs::core::ProbeEngine g_engine(1U);
bs::core::Ld2420Bootstrap g_radar_boot;
bs::hal::RadarUart g_radar;
bs::hal::ImuMpu6050 g_imu;
bs::hal::PiezoAdc g_piezo;
bs::hal::BleScanner g_ble;

// File LoRa d'une seule place : la trame la plus récente remplace l'ancienne et
// expire après kLoraPendingTtlMs. Elle ne bloque jamais la production ni l'USB.
uint8_t g_pending[bs::core::kAlertFrameSize];
uint32_t g_pending_ms = 0U;
uint32_t g_lora_expired = 0U;
bool g_has_pending = false;

#if BS_RADAR_RAW_USB
// Recopie telle quelle d'un bloc lu sur Serial1, sans jamais bloquer : si le tampon
// USB n'a pas la place, le bloc entier est jeté et compté (le décodeur hôte se resynchronise).
void mirrorRadarRawToUsb(const uint8_t* data, size_t len) {
    if (Serial.availableForWrite() < static_cast<int>(len)) {
        g_raw_usb_dropped += static_cast<uint32_t>(len);
        return;
    }
    const size_t written = Serial.write(data, len);
    if (written < len) {
        g_raw_usb_dropped += static_cast<uint32_t>(len - written);
    }
}
#endif

void serviceLora(uint32_t now_ms) {
    if (!g_has_pending) {
        return;
    }
    if ((now_ms - g_pending_ms) > bs::hw::kLoraPendingTtlMs) {
        g_has_pending = false; // radio en panne ou occupée trop longtemps
        ++g_lora_expired;
        return;
    }
    if (g_lora.send(g_pending, sizeof(g_pending), now_ms)) {
        g_has_pending = false;
        g_engine.notifyTxStarted(now_ms); // cooldown mesuré depuis le départ TX réel
    }
}

void probeLoop(uint32_t now_ms) {
#if BS_DIAG_TEXT
    g_diag.tick(now_ms, g_engine, g_piezo, g_lora);
#endif
    // Init bornée du LD2420 (mode énergie 0x04), entièrement non bloquante.
    uint8_t cmd[bs::core::kLd2420CmdMaxBytes];
    const size_t cmd_len = g_radar_boot.step(now_ms, g_engine.parser(), cmd, sizeof(cmd));
    if (cmd_len > 0U) {
        (void)g_radar.write(cmd, cmd_len);
    }
    g_engine.setRadarLink(g_radar_boot.link());

    uint8_t rx[64];
    const size_t n = g_radar.read(rx, sizeof(rx));
    if (n > 0U) {
#if BS_RADAR_RAW_USB
        mirrorRadarRawToUsb(rx, n); // avant le parseur : octets strictement inchangés
#endif
        (void)g_engine.feedRadarBytes(rx, n, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteRadarBytes(n);
#endif
    }

    int16_t ax = 0;
    int16_t ay = 0;
    int16_t az = 0;
    if (g_imu.poll(now_ms, ax, ay, az)) {
        g_engine.feedImuAccel(ax, ay, az, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteImu(ax, ay, az);
#endif
    }

    uint16_t peak = 0U;
    bool clipped = false;
    if (g_piezo.poll(micros(), peak, clipped)) {
        g_engine.feedPiezoWindow(peak, clipped, now_ms);
    }

    uint16_t ble = 0U;
    const bool ble_allowed = !g_lora.txBusy() && !g_has_pending;
    if (g_ble.poll(now_ms, ble_allowed, ble)) {
        g_engine.feedBleCount(ble, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteBle(ble);
#endif
    }

    g_lora.poll(now_ms); // fin TX (TX_DONE / timeout) et ré-init périodique si panne

    // Production indépendante de l'état LoRa : le miroir USB n'est jamais figé.
    bs::core::AlertFrameV2 frame;
    uint8_t encoded[bs::core::kAlertFrameSize];
    if (g_engine.poll(now_ms, frame) &&
        bs::core::encodeAlertFrame(frame, encoded, sizeof(encoded)) == bs::core::AlertFrameStatus::Ok) {
        mirrorToUsb(encoded);
        memcpy(g_pending, encoded, sizeof(g_pending));
        g_pending_ms = now_ms;
        g_has_pending = true;
    }
    serviceLora(now_ms);
}

#else // BS_ROLE_GATEWAY

void gatewayLoop(uint32_t now_ms) {
    g_lora.poll(now_ms); // ré-init périodique si la radio est en panne
    uint8_t buf[bs::hw::kLoraMaxPayloadBytes];
    size_t len = 0U;
    int16_t rssi = 0;
    if (g_lora.receive(buf, sizeof(buf), len, rssi) && bs::core::verifyAlertFrameCrc(buf, len)) {
        mirrorToUsb(buf);
    }
}

#endif

} // namespace

void setup() {
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0U); // ne jamais bloquer si aucun hôte USB n'est connecté
    bs::hal::boardInit();
    // En cas d'échec, LoraRadio coupe le PA et retente seule (poll) après un délai.
    const bool lora_ok = (g_lora.begin() == bs::HalStatus::OK);
#if BS_NODE_ROLE == BS_ROLE_PROBE
    (void)lora_ok;
    (void)g_radar.begin();
    (void)g_imu.begin();
    (void)g_piezo.begin();
    (void)g_ble.begin();
    g_engine.reset(millis());
    g_radar_boot.start(millis());
    g_engine.setRadarLink(g_radar_boot.link());
#if BS_DIAG_TEXT
    g_diag.begin(millis());
#endif
#else
    if (lora_ok) {
        (void)g_lora.startListening();
    }
#endif
}

void loop() {
#if BS_NODE_ROLE == BS_ROLE_PROBE
    probeLoop(millis());
#else
    gatewayLoop(millis());
#endif
}
