#ifndef BLINDSTORM_DIAG_TEXT_H
#define BLINDSTORM_DIAG_TEXT_H

// Nous réservons le diagnostic texte USB au profil de banc probe_diag.

#include <Arduino.h>
#include <esp_system.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/alert_frame.h"
#include "core/ld2420_bootstrap.h"
#include "core/probe_engine.h"
#include "core/tinyml_classifier.h"
#include "hal/hal_imu.h"
#include "hal/hal_lora.h"
#include "hal/hal_piezo.h"

namespace bs::diag {

inline constexpr uint32_t kPeriodMs = 500U;

// En-tête d'une capture IMU, attendu tel quel par station/tools/capture_imu.py :
//   n         compteur d'échantillons, lignes non écrites comprises (un trou = une perte)
//   t_ms      horodatage donné au moteur
//   ax,ay,az  mg ; gx,gy,gz : gyroscope brut (131 LSB par °/s)
//   pz,clip   fenêtre piézo terminée depuis la ligne précédente, vides sinon
//   imu       verdict du moteur après cet échantillon (valeur de bs::core::ImuState)
inline constexpr char kImuCsvHeader[] = "#IMU100 n,t_ms,ax,ay,az,gx,gy,gz,pz,clip,imu\n";

/// Panne provoquée au banc par « DIAG:FAULT=RADAR », « =IMU », « =LORA » ou « =LOOP » : la
/// reprise se vérifie sans toucher au câblage.
enum class FaultDrill : uint8_t { None, Radar, Imu, Lora, Loop };

/// Deux sorties, jamais en même temps : une ligne « [DIAG …] » toutes les kPeriodMs ou,
/// entre « DIAG:IMU=1 » et « DIAG:IMU=0 », une ligne CSV par échantillon IMU (100 Hz).
class DiagText {
public:
    void begin(uint32_t now_ms) noexcept { last_ms_ = now_ms; }

    /// Ligne reçue sur l'USB, sans son LF. Retourne la panne à provoquer. Toute autre
    /// commande est ignorée.
    FaultDrill onCommand(const char* line, size_t len) noexcept {
        const auto is = [line, len](const char* text) {
            return len == strlen(text) && memcmp(line, text, len) == 0;
        };
        if (is("DIAG:IMU=1")) {
            csv_on_ = true;
            csv_n_ = 0U;
            clearPiezoWindow();
            writeCsvHeader(); // sans attendre l'IMU : un MPU-6050 muet reste identifiable
        } else if (is("DIAG:IMU=0")) {
            csv_on_ = false;
        } else if (is("DIAG:FAULT=RADAR")) {
            return FaultDrill::Radar;
        } else if (is("DIAG:FAULT=IMU")) {
            return FaultDrill::Imu;
        } else if (is("DIAG:FAULT=LORA")) {
            return FaultDrill::Lora;
        } else if (is("DIAG:FAULT=LOOP")) {
            return FaultDrill::Loop;
        }
        return FaultDrill::None;
    }

    void noteRadarBytes(size_t n) noexcept { radar_bytes_ += static_cast<uint32_t>(n); }
    /// Relevé IMU ; `imu` = verdict du moteur après lui. Un relevé répété y figure aussi,
    /// sans être passé au moteur : un capteur figé reste ainsi visible.
    void noteImu(uint32_t now_ms, int16_t ax, int16_t ay, int16_t az,
                 const bs::hal::GyroRaw& gyro, bs::core::ImuState imu) noexcept {
        ax_ = ax;
        ay_ = ay;
        az_ = az;
        if (csv_on_) {
            writeCsvLine(now_ms, gyro, imu);
        }
    }
    /// Fenêtre piézo de 32 ms telle que mesurée. Si la boucle prend du retard (LoRa) et
    /// que deux fenêtres précèdent la même ligne : crête maximale, écrêtage cumulé.
    void notePiezo(uint16_t peak, bool clipped, uint16_t level) noexcept {
        pz_level_ = level;
        pz_seen_ = true;
        pz_peak_ = (peak > pz_peak_) ? peak : pz_peak_;
        pz_clipped_ = pz_clipped_ || clipped;
    }
    void noteBle(uint16_t count) noexcept { ble_ = count; }

    void tick(uint32_t now_ms, bs::core::ProbeEngine& engine, bs::hal::PiezoAdc& piezo,
              const bs::hal::LoraRadio& lora,
              const bs::core::Ld2420Bootstrap& radar_boot) noexcept {
        if ((now_ms - last_ms_) < kPeriodMs) {
            return;
        }
        last_ms_ = now_ms;

        const uint16_t piezo_max = piezo.takeDiagnosticPeak();
        const uint32_t radar_bytes = radar_bytes_;
        radar_bytes_ = 0U;
        if (csv_on_) {
            return; // capture IMU en cours : le CSV occupe seul le port série
        }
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

        // boot = esp_reset_reason() : 1 mise sous tension, 6 chien de garde de la boucle.
        char line[384];
        const int n = snprintf(
            line, sizeof(line),
            "[DIAG t=%lu] SX1262=%d %s ok=%lu to=%lu rx_ko=%lu reinit=%lu | "
            "MPU6050 ax=%d ay=%d az=%d mg %s | "
            "LD2420 %s rx=%lu o trame=%u o d=%u cm %s ML=%s | "
            "PIEZO max=%u/%u niveau=%u ADC perdu=%lu | "
            "BLE=%u | ENG=%s | relances=%lu boot=%d\r\n",
            static_cast<unsigned long>(now_ms), static_cast<int>(lora.initCode()),
            lora.ready() ? "pret" : "panne", static_cast<unsigned long>(tx.tx_done),
            static_cast<unsigned long>(tx.tx_timeout), static_cast<unsigned long>(tx.rx_failed),
            static_cast<unsigned long>(tx.reinit), imu_ok ? ax_ : 0, imu_ok ? ay_ : 0,
            imu_ok ? az_ : 0, imu_status, linkName(engine.radarLink()),
            static_cast<unsigned long>(radar_bytes), static_cast<unsigned>(parser.latestFrameBytes()),
            static_cast<unsigned>(radar.distance_cm), radar_status,
            ml.valid ? mlName(ml.cls) : "n/a", static_cast<unsigned>(piezo_max),
            static_cast<unsigned>(bs::core::ProbeEngineConfig{}.piezo_threshold),
            static_cast<unsigned>(pz_level_),
            static_cast<unsigned long>(piezo.droppedWindows()), static_cast<unsigned>(ble_),
            stateName(decision.state), static_cast<unsigned long>(radar_boot.relaunches()),
            static_cast<int>(esp_reset_reason()));
        if (n > 0 && static_cast<size_t>(n) < sizeof(line) && Serial.availableForWrite() >= n) {
            (void)Serial.write(reinterpret_cast<const uint8_t*>(line), static_cast<size_t>(n));
        }
    }

private:
    // Tout ou rien : une ligne tronquée fausserait le CSV.
    static bool writeWhole(const char* text, size_t len) noexcept {
        return Serial.availableForWrite() >= static_cast<int>(len) &&
               Serial.write(reinterpret_cast<const uint8_t*>(text), len) == len;
    }

    void writeCsvHeader() noexcept {
        csv_header_due_ = !writeWhole(kImuCsvHeader, sizeof(kImuCsvHeader) - 1U);
    }

    void clearPiezoWindow() noexcept {
        pz_seen_ = false;
        pz_clipped_ = false;
        pz_peak_ = 0U;
    }

    void writeCsvLine(uint32_t now_ms, const bs::hal::GyroRaw& gyro,
                      bs::core::ImuState imu) noexcept {
        if (csv_header_due_) {
            writeCsvHeader(); // tampon USB plein à l'activation : aucune donnée avant l'en-tête
            if (csv_header_due_) {
                return;
            }
        }
        const uint16_t n = csv_n_++; // avant l'écriture : une ligne perdue laisse un trou
        char window[12] = ",";
        if (pz_seen_) {
            (void)snprintf(window, sizeof(window), "%u,%u", static_cast<unsigned>(pz_peak_),
                           pz_clipped_ ? 1U : 0U);
        }
        char line[80];
        const int len = snprintf(line, sizeof(line), "%u,%lu,%d,%d,%d,%d,%d,%d,%s,%u\n",
                                 static_cast<unsigned>(n), static_cast<unsigned long>(now_ms),
                                 ax_, ay_, az_, gyro.x, gyro.y, gyro.z, window,
                                 static_cast<unsigned>(imu));
        if (len > 0 && static_cast<size_t>(len) < sizeof(line) &&
            writeWhole(line, static_cast<size_t>(len))) {
            clearPiezoWindow(); // ligne perdue : sa fenêtre piézo passe sur la suivante
        }
    }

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
    uint16_t csv_n_ = 0U;
    uint16_t pz_peak_ = 0U;
    uint16_t pz_level_ = 0U; // dernière fenêtre : ~1 890 si l'ampli du piézo est alimenté
    bool pz_seen_ = false;
    bool pz_clipped_ = false;
    bool csv_on_ = false;
    bool csv_header_due_ = false;
};

} // namespace bs::diag

#endif // BLINDSTORM_DIAG_TEXT_H
