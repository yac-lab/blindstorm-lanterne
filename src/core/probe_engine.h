#ifndef BLINDSTORM_CORE_PROBE_ENGINE_H
#define BLINDSTORM_CORE_PROBE_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/alert_frame.h"
#include "core/ld2420_bootstrap.h"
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
//   - Radar : confirmation après kConfirmReadings observations consécutives de même
//     classe ; retour au repos après kClearReadings observations « absent ».
//     L'absence explicite (état radar 0 / « OFF ») est traitée AVANT le classifieur
//     TinyML. En ASCII, seule « ON »/« OFF » vote ; « Range » met à jour la distance.
//     Après une coupure radar (> radar_timeout_ms), les anciens votes sont effacés.
//   - IMU (3 états) : Stable -> fusion complète ; EnMouvement -> décision et votes
//     invalidés, lectures ignorées ; Indisponible (muet) -> mode radar dégradé
//     (piézo ignoré). Toute reprise impose imu_stable_hold_ms de calme.
//     Un coup secoue aussi la Sonde : une secousse après une période calme reste en
//     attente knock_jolt_window_ms ; un front piézo dans ce délai l'attribue au coup,
//     sinon c'est un mouvement. La résonance d'un coup compté (knock_settle_ms) n'est
//     pas un mouvement, ni, jusqu'à knock_ring_ms après le coup, une rafale plus brève
//     que knock_burst_max_ms (main qui quitte la table).
//   - Piézo : un coup = front montant au-dessus du seuil, espacé d'au moins
//     kKnockMinGapMs ; une fenêtre écrêtée (rails ADC) n'entre jamais dans une
//     confirmation. Un front arrivé pendant une rafale IMU commencée plus de
//     knock_jolt_window_ms avant lui n'est pas un coup (la Sonde bougeait déjà). Un coup
//     ne compte qu'après knock_settle_ms sans secousse (les coups déjà mûrs restent
//     acquis) : une manipulation qui démarre par un choc n'atteint jamais Confirmed.
//   - Fusion : 2 coups non écrêtés en kKnockWindowMs, ou 1 coup non écrêté + radar
//     suspect => Confirmed. La première transition vers Confirmed est émise sans
//     attendre le cooldown ; le cooldown court depuis le départ TX réel.
// ============================================================================

struct ProbeEngineConfig {
    uint8_t  confirm_readings = 3U;        // lectures radar consécutives -> Confirmed
    uint8_t  clear_readings = 5U;          // lectures « absent » -> retour Idle
    // Crête ADC minimale d'un coup. Étage actif LMC6482AIN (gain 5,7x, repos 1,59 V) :
    // bruit de fond <= 198, frappe légère >= ~500, coup franc 1150..3200 (CSV 2026-12-23).
    uint16_t piezo_threshold = 450U;
    uint32_t knock_window_ms = 3000U;      // fenêtre de corrélation des coups
    uint32_t knock_min_gap_ms = 150U;      // anti-rebond entre deux coups
    // L'IMU (100 Hz) voit la secousse d'un coup 5 à 15 ms après l'impact, la fenêtre
    // piézo (32 ms) se ferme jusqu'à ~30 ms après : délai d'attribution de la secousse
    // au coup (banc 2026-12-23 : 10 coups sur 12 rejetés comme « Sonde en mouvement »).
    uint32_t knock_jolt_window_ms = 50U;
    uint32_t knock_settle_ms = 150U;       // résonance tolérée puis calme requis par coup
    // Main qui quitte la table après le coup (banc 2026-12-24 : secousse 150 à 330 ms
    // après le coup) : rafale brève tolérée jusqu'à knock_ring_ms après le dernier coup
    // compté. Plus longue, c'est une manipulation de la Sonde.
    uint32_t knock_ring_ms = 500U;
    uint32_t knock_burst_max_ms = 100U;
    uint16_t imu_motion_threshold_mg = 80U; // somme |delta| des 3 axes entre échantillons
    uint32_t imu_stable_hold_ms = 500U;    // calme requis avant « stable »
    uint32_t imu_stale_ms = 1000U;         // IMU muet au-delà -> non stable
    uint32_t radar_timeout_ms = bs::hw::kRadarSignalTimeoutMs;
    uint32_t alert_cooldown_ms = bs::hw::kLoraAlertCooldownMs;
    uint32_t heartbeat_ms = bs::hw::kLoraHeartbeatMs;
};

/// État de l'IMU vu par la fusion.
enum class ImuState : uint8_t {
    Unavailable = 0, // jamais vu ou muet > imu_stale_ms : mode radar dégradé
    Moving = 1,      // secousse ou période de calme après reprise
    Stable = 2,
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

    /// Injecte des octets UART du LD2420. Retourne le nombre d'observations de présence
    /// (une par cycle radar : trame binaire ou ligne « ON »/« OFF » ; « Range » exclu).
    size_t feedRadarBytes(const uint8_t* data, size_t len, uint32_t now_ms) noexcept;
    /// Injecte directement une lecture radar déjà décodée (tests, rejeu).
    void feedRadarReading(const RadarReading& reading, uint32_t now_ms) noexcept;
    /// Accélération MPU-6050 en milli-g (axes x, y, z).
    void feedImuAccel(int16_t ax_mg, int16_t ay_mg, int16_t az_mg, uint32_t now_ms) noexcept;
    /// Crête piézo (comptes ADC au-dessus de la ligne de base) d'une fenêtre de 256 points.
    void feedPiezoPeak(uint16_t peak_counts, uint32_t now_ms) noexcept {
        feedPiezoWindow(peak_counts, false, now_ms);
    }
    /// Idem avec indicateur d'écrêtage aux rails ADC (fenêtre exclue des confirmations).
    void feedPiezoWindow(uint16_t peak_counts, bool clipped, uint32_t now_ms) noexcept;
    /// Nombre d'appareils BLE du dernier Repérage RF passif (saturé à 255).
    void feedBleCount(uint16_t count, uint32_t now_ms) noexcept;

    /// Décision de fusion à l'instant `now_ms` (applique les expirations).
    ProbeDecision evaluate(uint32_t now_ms) noexcept;

    /// Construit la prochaine trame (Alert si état != Idle avec anti-rafale,
    /// sinon Heartbeat périodique). Retourne faux si rien à émettre.
    bool poll(uint32_t now_ms, AlertFrameV2& out) noexcept;

    /// Départ TX LoRa réel : le cooldown anti-rafale est mesuré à partir d'ici.
    void notifyTxStarted(uint32_t now_ms) noexcept;
    /// État de la liaison LD2420 (init bornée). Booting : lectures non votantes.
    void setRadarLink(RadarLink link) noexcept;
    RadarLink radarLink() const noexcept { return link_; }

    ImuState imuState(uint32_t now_ms) const noexcept;
    bool isImuStable(uint32_t now_ms) const noexcept { return imuState(now_ms) == ImuState::Stable; }
    bool isRadarLost(uint32_t now_ms) const noexcept;
    const Ld2420Parser& parser() const noexcept { return parser_; }

private:
    // Single : au moins un coup ; Double : au moins deux coups non écrêtés.
    enum class KnockLevel : uint8_t { None = 0, Single = 1, Double = 2 };

    bool processRadar(const RadarReading& reading, uint32_t now_ms) noexcept;
    void clearRadarTracker() noexcept;
    void clearKnocks() noexcept;
    void invalidateVotes() noexcept;
    void noteMotion(uint32_t now_ms) noexcept;
    void settleJolt(uint32_t now_ms) noexcept;
    void settleKnocks(uint32_t now_ms) noexcept;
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
    uint32_t knock_settle_ref_ms_ = 0U; // les coups comptés mûrissent knock_settle_ms après
    uint32_t jolt_ms_ = 0U;             // début de la secousse en attente
    uint32_t last_motion_ms_ = 0U;      // dernier échantillon IMU au-dessus du seuil
    uint32_t burst_start_ms_ = 0U;      // début de la rafale de secousses en cours
    uint32_t last_tx_ms_ = 0U;
    int16_t prev_ax_ = 0;
    int16_t prev_ay_ = 0;
    int16_t prev_az_ = 0;
    uint16_t piezo_peak_since_tx_ = 0U;
    uint16_t seq_ = 0U;
    AlertClass radar_cls_ = AlertClass::None;
    AlertState radar_state_ = AlertState::Idle;
    AlertClass sent_cls_ = AlertClass::None;
    AlertState sent_state_ = AlertState::Idle;
    RadarLink link_ = RadarLink::Ready;
    uint8_t radar_conf_ = 0U;
    uint8_t positive_streak_ = 0U;
    uint8_t absent_streak_ = 0U;
    uint8_t knock_count_ = 0U;
    uint8_t clean_knock_count_ = 0U; // coups sans écrêtage ADC
    uint8_t settled_knock_count_ = 0U; // coups mûrs : seuls vus par la fusion
    uint8_t settled_clean_count_ = 0U;
    uint8_t ble_count_ = 0U;
    uint8_t node_id_ = 0U;
    bool has_radar_ = false;
    bool imu_seen_ = false;
    bool piezo_above_ = false;
    bool knock_since_tx_ = false;
    bool jolt_pending_ = false; // secousse qu'un front piézo peut encore attribuer à un coup
    bool motion_seen_ = false;  // au moins une secousse depuis reset()
    bool has_tx_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_PROBE_ENGINE_H
