#include <Arduino.h>

#include "config.h"
#include "core/alert_frame.h"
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

namespace {

bs::hal::LoraRadio g_lora;
#if BS_DIAG_TEXT
bs::diag::DiagText g_diag;
#endif

void mirrorToUsb(const uint8_t* frame) {
#if BS_DIAG_TEXT
    (void)frame; // flux binaire coupé : la ligne texte occupe le port série
#else
    if (Serial.availableForWrite() >= static_cast<int>(bs::core::kAlertFrameSize)) {
        (void)Serial.write(frame, bs::core::kAlertFrameSize);
    }
#endif
}

#if BS_NODE_ROLE == BS_ROLE_PROBE

bs::core::ProbeEngine g_engine(1U);
bs::hal::RadarUart g_radar;
bs::hal::ImuMpu6050 g_imu;
bs::hal::PiezoAdc g_piezo;
bs::hal::BleScanner g_ble;

uint8_t g_pending[bs::core::kAlertFrameSize];
bool g_has_pending = false;

void probeLoop(uint32_t now_ms) {
#if BS_DIAG_TEXT
    g_diag.tick(now_ms, g_engine, g_piezo);
#endif
    uint8_t rx[64];
    const size_t n = g_radar.read(rx, sizeof(rx));
    if (n > 0U) {
        g_engine.feedRadarBytes(rx, n, now_ms);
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
    } else if (!g_imu.ready()) {
        g_diag.noteImuUnavailable();
#endif
    }

    uint16_t peak = 0U;
    if (g_piezo.poll(micros(), peak)) {
        g_engine.feedPiezoPeak(peak, now_ms);
    }

    uint16_t ble = 0U;
    if (g_ble.poll(now_ms, ble)) {
        g_engine.feedBleCount(ble, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteBle(ble);
#endif
    }

    g_lora.poll(now_ms);

    // Une trame en attente doit partir avant d'en produire une nouvelle.
    if (g_has_pending) {
        if (g_lora.send(g_pending, sizeof(g_pending), now_ms)) {
            g_has_pending = false;
        }
        return;
    }

    bs::core::AlertFrameV2 frame;
    if (g_engine.poll(now_ms, frame) &&
        bs::core::encodeAlertFrame(frame, g_pending, sizeof(g_pending)) == bs::core::AlertFrameStatus::Ok) {
        mirrorToUsb(g_pending);
        g_has_pending = !g_lora.send(g_pending, sizeof(g_pending), now_ms);
    }
}

#else // BS_ROLE_GATEWAY

void gatewayLoop() {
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
    (void)g_lora.begin();
#if BS_NODE_ROLE == BS_ROLE_PROBE
    (void)g_radar.begin();
    (void)g_imu.begin();
    (void)g_piezo.begin();
    (void)g_ble.begin();
    g_engine.reset(millis());
#if BS_DIAG_TEXT
    g_diag.begin(millis(), g_lora.initCode());
#endif
#else
    (void)g_lora.startListening();
#endif
}

void loop() {
#if BS_NODE_ROLE == BS_ROLE_PROBE
    probeLoop(millis());
#else
    gatewayLoop();
#endif
}
