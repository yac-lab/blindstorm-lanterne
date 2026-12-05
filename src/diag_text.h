#ifndef BLINDSTORM_DIAG_TEXT_H
#define BLINDSTORM_DIAG_TEXT_H

// Nous réservons le diagnostic texte USB au profil de banc probe_diag.

#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>

#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "core/tinyml_classifier.h"
#include "hal/hal_lora.h"
#include "hal/hal_piezo.h"

namespace bs::diag {

inline constexpr uint32_t kPeriodMs = 500U;

class DiagText {
public:
    void begin(uint32_t now_ms) noexcept { last_ms_ = now_ms; }
    void noteRadarBytes(size_t n) noexcept { radar_bytes_ += static_cast<uint32_t>(n); }
    void noteImu(int16_t ax, int16_t ay, int16_t az) noexcept {
        ax_ = ax;
        ay_ = ay;
        az_ = az;
    }
    void noteBle(uint16_t count) noexcept { ble_ = count; }

    void tick(uint32_t now_ms, bs::core::ProbeEngine& engine, bs::hal::PiezoAdc& piezo,
              const bs::hal::LoraRadio& lora) noexcept {
        if ((now_ms - last_ms_) < kPeriodMs) {
            return;
        }
        last_ms_ = now_ms;

        const uint16_t piezo_max = piezo.takeDiagnosticPeak();
        const uint32_t radar_bytes = radar_bytes_;
        radar_bytes_ = 0U;
        const auto& parser = engine.parser();
        const auto& radar = parser.latest();
        const char* radar_status = parser.hasReading() ? radarName(radar.state) : "attente";
        const auto ml = bs::core::classifyRadarReading(radar);
        const auto decision = engine.evaluate(now_ms);
        const bs::core::ImuState imu = engine.imuState(now_ms);
        const bool imu_ok = (imu != bs::core::ImuState::Unavailable);
        const char* imu_status = !imu_ok ? "indispo(radar degrade)"
                                 : (imu == bs::core::ImuState::Stable) ? "stable"
                                                                       : "mouvement";
        const auto& tx = lora.stats();

        char line[288];
        const int n = snprintf(
            line, sizeof(line),
            "[DIAG t=%lu] SX1262=%d %s ok=%lu to=%lu | MPU6050 ax=%d ay=%d az=%d mg %s | "
            "LD2420 %s rx=%lu o trame=%u o d=%u cm %s ML=%s | PIEZO max=%u/%u ADC perdu=%lu | "
            "BLE=%u | ENG=%s\r\n",
            static_cast<unsigned long>(now_ms), static_cast<int>(lora.initCode()),
            lora.ready() ? "pret" : "panne", static_cast<unsigned long>(tx.tx_done),
            static_cast<unsigned long>(tx.tx_timeout), imu_ok ? ax_ : 0, imu_ok ? ay_ : 0,
            imu_ok ? az_ : 0, imu_status, linkName(engine.radarLink()),
            static_cast<unsigned long>(radar_bytes), static_cast<unsigned>(parser.latestFrameBytes()),
            static_cast<unsigned>(radar.distance_cm), radar_status,
            ml.valid ? mlName(ml.cls) : "n/a", static_cast<unsigned>(piezo_max),
            static_cast<unsigned>(bs::core::ProbeEngineConfig{}.piezo_threshold),
            static_cast<unsigned long>(piezo.droppedWindows()), static_cast<unsigned>(ble_),
            stateName(decision.state));
        if (n > 0 && static_cast<size_t>(n) < sizeof(line) && Serial.availableForWrite() >= n) {
            (void)Serial.write(reinterpret_cast<const uint8_t*>(line), static_cast<size_t>(n));
        }
    }

private:
    static const char* radarName(bs::core::RadarTargetState state) noexcept {
        switch (state) {
        case bs::core::RadarTargetState::Moving:        return "mouvement";
        case bs::core::RadarTargetState::Static:        return "statique";
        case bs::core::RadarTargetState::PresentSimple: return "presence";
        default:                                       return "absent";
        }
    }

    static const char* linkName(bs::core::RadarLink l) noexcept {
        switch (l) {
        case bs::core::RadarLink::Ready:    return "energie";
        case bs::core::RadarLink::Degraded: return "degrade";
        default:                            return "init";
        }
    }

    static const char* mlName(bs::core::RadarClass c) noexcept {
        switch (c) {
        case bs::core::RadarClass::Static:  return "statique";
        case bs::core::RadarClass::Dynamic: return "dynamique";
        default:                            return "absent";
        }
    }
    static const char* stateName(bs::core::AlertState s) noexcept {
        switch (s) {
        case bs::core::AlertState::Suspect:   return "Suspect";
        case bs::core::AlertState::Confirmed: return "Confirmed";
        default:                              return "Idle";
        }
    }
    uint32_t last_ms_ = 0U;
    uint32_t radar_bytes_ = 0U;
    int16_t ax_ = 0;
    int16_t ay_ = 0;
    int16_t az_ = 0;
    uint16_t ble_ = 0U;
};

} // namespace bs::diag

#endif // BLINDSTORM_DIAG_TEXT_H
