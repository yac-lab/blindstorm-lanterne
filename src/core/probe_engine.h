#ifndef BLINDSTORM_CORE_PROBE_ENGINE_H
#define BLINDSTORM_CORE_PROBE_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/alert_frame.h"
#include "core/ld2420_parser.h"
#include "core/tinyml_classifier.h"

namespace bs::core {

// ============================================================================
// Moteur de fusion de la Sonde — machine à états pure (zéro HAL, zéro heap).
//
// Entrées (toutes horodatées par `now_ms` injecté) :
//   - octets bruts du LD2420 -> Ld2420Parser -> classifieur TinyML
//   - accélération MPU-6050 (mg) : Sonde stable / en mouvement
//   - crête piézo d'une fenêtre de kPiezoWindowSamples : détection de coup frappé
//   - nombre d'appareils du dernier Repérage RF passif (BLE)
// Sortie : AlertFrameV2 prête pour encodeAlertFrame() via poll().
//
// Anti-faux-positifs :
//   - Radar : confirmation après kConfirmReadings lectures consécutives de même
//     classe ; retour au repos après kClearReadings lectures « absent ».
//   - IMU : si la Sonde bouge, les lectures radar sont ignorées (compteurs gelés)
//     et les chocs piézo sont rejetés.
//   - Piézo : un coup = front montant au-dessus du seuil, espacé d'au moins
//     kKnockMinGapMs ; une vibration soutenue ne compte qu'une fois.
//   - Fusion : 2 coups en kKnockWindowMs, ou 1 coup + radar suspect => Confirmed.
// ============================================================================

struct ProbeEngineConfig {
    uint8_t  confirm_readings = 3U;        // lectures radar consécutives -> Confirmed
    uint8_t  clear_readings = 5U;          // lectures « absent » -> retour Idle
    uint16_t piezo_threshold = 800U;       // crête ADC minimale d'un coup
    uint32_t knock_window_ms = 3000U;      // fenêtre de corrélation des coups
    uint32_t knock_min_gap_ms = 150U;      // anti-rebond entre deux coups
    uint16_t imu_motion_threshold_mg = 80U; // somme |delta| des 3 axes entre échantillons
    uint32_t imu_stable_hold_ms = 500U;    // calme requis avant « stable »
    uint32_t imu_stale_ms = 1000U;         // IMU muet au-delà -> non stable
    uint32_t radar_timeout_ms = bs::hw::kRadarSignalTimeoutMs;
    uint32_t alert_cooldown_ms = bs::hw::kLoraAlertCooldownMs;
    uint32_t heartbeat_ms = bs::hw::kLoraHeartbeatMs;
};

/// Décision courante de la machine d'états (avant sérialisation).
struct ProbeDecision {
    AlertClass cls = AlertClass::None;
    AlertState state = AlertState::Idle;
    uint8_t confidence_pct = 0U;
};

class ProbeEngine {
public:
    explicit ProbeEngine(uint8_t node_id = 0U,
                         const ProbeEngineConfig& config = ProbeEngineConfig{}) noexcept;

    void reset(uint32_t now_ms = 0U) noexcept;

    /// Injecte des octets UART du LD2420 ; traite chaque nouvelle lecture. Retourne leur nombre.
    size_t feedRadarBytes(const uint8_t* data, size_t len, uint32_t now_ms) noexcept;
    /// Injecte directement une lecture radar déjà décodée (tests, rejeu).
    void feedRadarReading(const RadarReading& reading, uint32_t now_ms) noexcept;
    /// Accélération MPU-6050 en milli-g (axes x, y, z).
    void feedImuAccel(int16_t ax_mg, int16_t ay_mg, int16_t az_mg, uint32_t now_ms) noexcept;
    /// Crête piézo (comptes ADC au-dessus de la ligne de base) d'une fenêtre de 256 points.
    void feedPiezoPeak(uint16_t peak_counts, uint32_t now_ms) noexcept;
    /// Nombre d'appareils BLE du dernier Repérage RF passif (saturé à 255).
    void feedBleCount(uint16_t count, uint32_t now_ms) noexcept;

    /// Décision de fusion à l'instant `now_ms` (applique les expirations).
    ProbeDecision evaluate(uint32_t now_ms) noexcept;

    /// Construit la prochaine trame (Alert si état != Idle avec anti-rafale,
    /// sinon Heartbeat périodique). Retourne faux si rien à émettre.
    bool poll(uint32_t now_ms, AlertFrameV2& out) noexcept;

    bool isImuStable(uint32_t now_ms) const noexcept;
    bool isRadarLost(uint32_t now_ms) const noexcept;
    const Ld2420Parser& parser() const noexcept { return parser_; }

private:
    enum class KnockLevel : uint8_t { None = 0, Single = 1, Double = 2 };

    void processRadar(const RadarReading& reading, uint32_t now_ms) noexcept;
    void clearRadarTracker() noexcept;
    KnockLevel knockLevel(uint32_t now_ms) noexcept;

    ProbeEngineConfig cfg_;
    Ld2420Parser parser_;
    RadarReading last_reading_{};
    uint32_t last_radar_ms_ = 0U;
    uint32_t origin_ms_ = 0U;
    uint32_t last_imu_ms_ = 0U;
    uint32_t last_unstable_ms_ = 0U;
    uint32_t first_knock_ms_ = 0U;
    uint32_t last_knock_ms_ = 0U;
    uint32_t last_tx_ms_ = 0U;
    int16_t prev_ax_ = 0;
    int16_t prev_ay_ = 0;
    int16_t prev_az_ = 0;
    uint16_t piezo_peak_since_tx_ = 0U;
    uint16_t seq_ = 0U;
    AlertClass radar_cls_ = AlertClass::None;
    AlertState radar_state_ = AlertState::Idle;
    uint8_t radar_conf_ = 0U;
    uint8_t positive_streak_ = 0U;
    uint8_t absent_streak_ = 0U;
    uint8_t knock_count_ = 0U;
    uint8_t ble_count_ = 0U;
    uint8_t node_id_ = 0U;
    bool has_radar_ = false;
    bool imu_seen_ = false;
    bool piezo_above_ = false;
    bool knock_since_tx_ = false;
    bool has_tx_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_PROBE_ENGINE_H
