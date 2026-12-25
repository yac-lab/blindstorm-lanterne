#ifndef BLINDSTORM_CORE_PROBE_ENGINE_H
#define BLINDSTORM_CORE_PROBE_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/alert_frame.h"
#include "core/hand_detector.h"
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
//   - gyroscope MPU-6050 (brut) : Sonde posée / en main (core/hand_detector.h)
//   - crête piézo d'une fenêtre de kPiezoWindowSamples : détection de coup frappé
//   - niveau moyen de la même fenêtre : ampli du piézo alimenté ou non
//   - nombre d'appareils du dernier Repérage RF passif (BLE)
// Sortie : AlertFrameV2 prête pour encodeAlertFrame() via poll().
//
// Anti-faux-positifs :
//   - Radar : confirmation après kConfirmReadings observations consécutives de même
//     classe ; retour au repos après kClearReadings observations « absent ».
//     L'absence explicite (état radar 0 / « OFF ») est traitée AVANT le classifieur
//     TinyML. En ASCII, seule « ON »/« OFF » vote ; « Range » met à jour la distance.
//     Après une coupure radar (> radar_timeout_ms), les anciens votes sont effacés.
//   - Radar sans énergies (mode texte d'usine) : un indice, jamais plus. L'écho fantôme
//     d'une pièce vide (~105 cm) y ressemble à une présence ; ni sa répétition ni un coup
//     ne le confirment.
//   - L'accéléromètre arbitre le radar (3 états) : Stable -> il vote ; EnMouvement ->
//     votes effacés, lectures ignorées ; Indisponible (muet ou figé) -> mode radar dégradé
//     (piézo ignoré). Toute reprise impose imu_stable_hold_ms de calme.
//     Un coup secoue aussi la Sonde : une secousse après une période calme reste en
//     attente knock_jolt_window_ms ; un front piézo dans ce délai l'attribue au coup,
//     sinon c'est un mouvement. La vibration d'un coup compté (knock_settle_ms) n'est pas
//     un mouvement.
//   - Le gyroscope arbitre le piézo : Sonde en main -> coups effacés, fronts ignorés ;
//     Sonde posée -> aucune secousse n'efface un coup.
//   - Piézo : un coup = front montant au-dessus du seuil, espacé d'au moins
//     knock_min_gap_ms. Il compte même s'il touche les rails de l'ADC : un coup fort est
//     un coup. Il n'est retenu qu'une fois mûr, knock_settle_ms plus tard : les doigts
//     heurtent la Sonde avant de la soulever, et la prise en main efface alors ces chocs.
//     Mûr, un front bien plus faible que le coup qui le précède de peu est son rebond.
//   - Ampli du piézo sans courant : son entrée flottante capte le radar et imite des coups
//     (banc 2026-12-25). Son niveau moyen le trahit : coups effacés, piézo ignoré, crête
//     transmise nulle. Un étage alimenté ne donne jamais 0 en continu.
//   - Fusion : 2 coups à knock_window_ms d'écart au plus, ou 1 coup + radar suspect en
//     mode énergie => Confirmed. La fenêtre glisse : chaque coup se compare au
//     précédent et l'alerte tient knock_window_ms après le dernier. La première
//     transition vers Confirmed est émise sans attendre le cooldown ; le cooldown court
//     depuis le départ TX réel.
// ============================================================================

struct ProbeEngineConfig {
    uint8_t  confirm_readings = 3U;        // lectures radar consécutives -> Confirmed
    uint8_t  clear_readings = 5U;          // lectures « absent » -> retour Idle
    // Crête ADC minimale d'un coup. Étage actif LMC6482AIN (gain 5,7x, repos 1,59 V) :
    // bruit de fond <= 198, frappe légère >= ~500, coup franc 1150..3200 (CSV 2026-12-23).
    uint16_t piezo_threshold = 450U;
    // Niveau moyen d'une fenêtre piézo : ~1 890 points (1,59 V) quand l'ampli est alimenté,
    // 373 au plus sans courant.
    uint16_t piezo_level_min = 1000U;
    uint16_t piezo_level_max = 3000U;
    uint8_t  piezo_level_windows = 16U;    // fenêtres de suite (0,5 s) avant de changer d'avis
    uint32_t knock_window_ms = 3000U;      // écart maximal de deux coups, puis tenue de l'alerte
    uint32_t knock_min_gap_ms = 150U;      // en deçà : le même coup
    // Rebonds d'un coup fort : 160 à 320 ms après lui, à 0,3 fois sa crête au plus. Second
    // coup d'un double coup : à 0,8 fois au moins (captures du 2026-12-25).
    uint32_t knock_rebound_ms = 500U;
    // L'IMU (100 Hz) voit la secousse d'un coup 5 à 15 ms après l'impact, la fenêtre
    // piézo (32 ms) se ferme jusqu'à ~30 ms après : délai d'attribution de la secousse
    // au coup (banc 2026-12-23 : 10 coups sur 12 rejetés comme « Sonde en mouvement »).
    uint32_t knock_jolt_window_ms = 50U;
    // Un coup mûrit en 1,2 s : lors d'une prise en main, le premier contact précède de 0,9 s
    // le verdict du gyroscope. Pendant ce temps, une secousse est la vibration du coup (jusqu'à
    // 1,03 s après un coup fort) ; captures du 2026-12-25.
    uint32_t knock_settle_ms = 1200U;
    uint16_t imu_motion_threshold_mg = 80U; // somme |delta| des 3 axes entre échantillons
    uint32_t imu_stable_hold_ms = 500U;    // calme requis avant « stable »
    uint32_t imu_stale_ms = 1000U;         // IMU muet au-delà -> non stable
    HandDetectorConfig hand{};             // « Sonde en main » (gyroscope)
    uint32_t radar_timeout_ms = bs::hw::kRadarSignalTimeoutMs;
    uint32_t alert_cooldown_ms = bs::hw::kLoraAlertCooldownMs;
    uint32_t heartbeat_ms = bs::hw::kLoraHeartbeatMs;
};

/// État de l'IMU vu par la fusion.
enum class ImuState : uint8_t {
    Unavailable = 0, // jamais vu, muet > imu_stale_ms ou déclaré perdu : radar dégradé
    Moving = 1,      // secousse, Sonde en main ou période de calme après reprise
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
    /// Gyroscope brut du même échantillon (±250 °/s), juste après feedImuAccel(). Sans lui,
    /// rien ne prouve que la Sonde est posée : le piézo reste ignoré.
    void feedImuGyro(int16_t gx, int16_t gy, int16_t gz, uint32_t now_ms) noexcept;
    /// Capteur IMU perdu (bus muet ou valeurs figées) : indisponible tout de suite, jusqu'au
    /// prochain feedImuAccel().
    void notifyImuLost() noexcept;
    /// Crête piézo (comptes ADC au-dessus de la ligne de base) d'une fenêtre de 256 points.
    void feedPiezoPeak(uint16_t peak_counts, uint32_t now_ms) noexcept;
    /// Niveau moyen (comptes ADC) de la même fenêtre, juste avant feedPiezoPeak().
    void feedPiezoLevel(uint16_t level_counts) noexcept;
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

    /// Stable : ni secousse (accéléromètre), ni Sonde en main (gyroscope).
    ImuState imuState(uint32_t now_ms) const noexcept;
    bool isImuStable(uint32_t now_ms) const noexcept { return imuState(now_ms) == ImuState::Stable; }
    bool isRadarLost(uint32_t now_ms) const noexcept;
    const Ld2420Parser& parser() const noexcept { return parser_; }

private:
    struct Knock {
        uint32_t ms;
        uint16_t peak; // la plus forte de ses fenêtres
    };
    /// Instant mémorisé, vide tant que rien n'est arrivé.
    struct Stamp {
        uint32_t ms = 0U;
        bool set = false;
    };
    // Au plus knock_settle_ms / knock_min_gap_ms = 8 coups en attente ; le double par marge.
    static constexpr uint8_t kMaxFreshKnocks = 16U;

    ImuState motionState(uint32_t now_ms) const noexcept;
    bool processRadar(const RadarReading& reading, uint32_t now_ms) noexcept;
    void clearRadarTracker() noexcept;
    void clearKnocks() noexcept;
    void noteMotion(uint32_t now_ms) noexcept;
    void settleJolt(uint32_t now_ms) noexcept;
    void addFreshKnock(uint32_t now_ms, uint16_t peak) noexcept;
    void settleKnocks(uint32_t now_ms) noexcept;
    bool hasKnock() const noexcept { return fresh_count_ > 0U || last_settled_.set; }
    bool isRecent(const Stamp& s, uint32_t now_ms) const noexcept {
        return s.set && (now_ms - s.ms) <= cfg_.knock_window_ms;
    }

    ProbeEngineConfig cfg_;
    Ld2420Parser parser_;
    HandDetector hand_;
    RadarReading last_reading_{};
    uint32_t last_radar_ms_ = 0U;
    uint32_t origin_ms_ = 0U;
    uint32_t last_imu_ms_ = 0U;
    uint32_t last_unstable_ms_ = 0U;
    uint32_t last_knock_ms_ = 0U;
    Knock fresh_[kMaxFreshKnocks]{}; // coups frais, du plus ancien au plus récent
    // Coups mûrs, seuls vus par la fusion :
    Stamp last_settled_{}; // dernier coup
    Stamp last_pair_{};    // dernier coup qui en suit un autre d'assez près
    uint32_t jolt_ms_ = 0U;             // début de la secousse en attente
    uint32_t last_motion_ms_ = 0U;      // dernier échantillon IMU au-dessus du seuil
    uint32_t last_tx_ms_ = 0U;
    int16_t prev_ax_ = 0;
    int16_t prev_ay_ = 0;
    int16_t prev_az_ = 0;
    uint16_t settled_peak_ = 0U; // crête du coup last_settled_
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
    uint8_t fresh_count_ = 0U;
    uint8_t level_doubt_ = 0U; // fenêtres de suite dont le niveau contredit piezo_powered_
    uint8_t ble_count_ = 0U;
    uint8_t node_id_ = 0U;
    bool has_radar_ = false;
    bool radar_energy_ = false; // dernière présence votée avec les énergies des portes
    bool imu_seen_ = false;
    bool piezo_above_ = false;
    bool piezo_powered_ = true;
    bool knock_since_tx_ = false;
    bool jolt_pending_ = false; // secousse qu'un front piézo peut encore attribuer à un coup
    bool has_tx_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_PROBE_ENGINE_H
