#include "core/probe_engine.h"

namespace bs::core {

namespace {

constexpr uint8_t kFallbackConfidencePct = 60U; // Lecture sans énergies de portes : un indice
constexpr uint8_t kKnockSingleConfidencePct = 60U;
constexpr uint8_t kKnockDoubleConfidencePct = 90U;
constexpr uint8_t kCorroboratedConfidencePct = 90U;

int32_t absDiff(int16_t a, int16_t b) noexcept {
    const int32_t d = static_cast<int32_t>(a) - static_cast<int32_t>(b);
    return (d < 0) ? -d : d;
}

AlertClass toAlertClass(RadarClass c) noexcept {
    switch (c) {
        case RadarClass::Dynamic: return AlertClass::Presence;
        case RadarClass::Static:  return AlertClass::VitalSign;
        case RadarClass::Absent:  break;
    }
    return AlertClass::None;
}

// Repli quand le LD2420 n'a pas fourni les énergies (mode ASCII simple).
TinyMlResult fallbackFromState(RadarTargetState s) noexcept {
    switch (s) {
        case RadarTargetState::Moving:
        case RadarTargetState::PresentSimple:
            return TinyMlResult{RadarClass::Dynamic, kFallbackConfidencePct, true};
        case RadarTargetState::Static:
            return TinyMlResult{RadarClass::Static, kFallbackConfidencePct, true};
        case RadarTargetState::None:
            break;
    }
    return TinyMlResult{RadarClass::Absent, kFallbackConfidencePct, true};
}

} // namespace

ProbeEngine::ProbeEngine(uint8_t node_id, const ProbeEngineConfig& config) noexcept
    : cfg_(config), parser_(0U), hand_(config.hand), node_id_(node_id) {}

void ProbeEngine::reset(uint32_t now_ms) noexcept {
    const uint8_t node = node_id_;
    const ProbeEngineConfig cfg = cfg_;
    *this = ProbeEngine(node, cfg);
    parser_.reset(now_ms);
    origin_ms_ = now_ms;
}

size_t ProbeEngine::feedRadarBytes(const uint8_t* data, size_t len, uint32_t now_ms) noexcept {
    if (data == nullptr) {
        return 0U;
    }
    size_t observations = 0U;
    for (size_t i = 0U; i < len; ++i) {
        if (parser_.feedByte(data[i], now_ms) && processRadar(parser_.latest(), now_ms)) {
            ++observations;
        }
    }
    return observations;
}

void ProbeEngine::feedRadarReading(const RadarReading& reading, uint32_t now_ms) noexcept {
    (void)processRadar(reading, now_ms);
}

void ProbeEngine::clearKnocks() noexcept {
    fresh_count_ = 0U;
    last_settled_ = Stamp{};
    last_pair_ = Stamp{};
}

void ProbeEngine::feedImuAccel(int16_t ax_mg, int16_t ay_mg, int16_t az_mg,
                               uint32_t now_ms) noexcept {
    settleJolt(now_ms);
    const bool resumed = !imu_seen_ || (now_ms - last_imu_ms_) > cfg_.imu_stale_ms;
    if (resumed) {
        // Premier échantillon ou reprise après silence : période de calme imposée.
        last_unstable_ms_ = now_ms;
        jolt_pending_ = false;
        clearRadarTracker();
        clearKnocks();
        hand_.reset();
    } else {
        const int32_t motion = absDiff(ax_mg, prev_ax_) + absDiff(ay_mg, prev_ay_) +
                               absDiff(az_mg, prev_az_);
        if (motion > static_cast<int32_t>(cfg_.imu_motion_threshold_mg)) {
            noteMotion(now_ms);
        }
    }
    imu_seen_ = true;
    prev_ax_ = ax_mg;
    prev_ay_ = ay_mg;
    prev_az_ = az_mg;
    last_imu_ms_ = now_ms;
}

void ProbeEngine::feedImuGyro(int16_t gx, int16_t gy, int16_t gz, uint32_t now_ms) noexcept {
    if (!hand_.feed(gx, gy, gz)) {
        return; // bloc de 50 ms en cours
    }
    if (hand_.inHand()) {
        clearKnocks(); // c'était une prise en main, pas des coups
    } else {
        settleKnocks(now_ms);
    }
}

void ProbeEngine::notifyImuLost() noexcept {
    imu_seen_ = false;
    clearKnocks(); // une prise en main ne pourrait plus les démentir
}

// Échantillon IMU au-dessus du seuil : vibration d'un coup compté, secousse qu'un coup
// peut encore expliquer, ou mouvement de la Sonde.
void ProbeEngine::noteMotion(uint32_t now_ms) noexcept {
    last_motion_ms_ = now_ms;
    if (hasKnock() && (now_ms - last_knock_ms_) <= cfg_.knock_settle_ms) {
        return; // vibration du coup : pas un mouvement de la Sonde
    }
    if (motionState(now_ms) == ImuState::Stable) {
        if (!jolt_pending_) {
            jolt_pending_ = true; // tranché par settleJolt() ou par un front piézo
            jolt_ms_ = now_ms;
        }
        return;
    }
    last_unstable_ms_ = now_ms;
    clearRadarTracker(); // jamais de présence figée pendant un mouvement
}

// Secousse en attente qu'aucun coup n'explique plus : la Sonde a bougé.
void ProbeEngine::settleJolt(uint32_t now_ms) noexcept {
    if (jolt_pending_ && (now_ms - jolt_ms_) > cfg_.knock_jolt_window_ms) {
        jolt_pending_ = false;
        last_unstable_ms_ = last_motion_ms_;
        clearRadarTracker();
    }
}

ImuState ProbeEngine::imuState(uint32_t now_ms) const noexcept {
    const ImuState motion = motionState(now_ms);
    return (motion == ImuState::Stable && hand_.inHand()) ? ImuState::Moving : motion;
}

// Verdict de l'accéléromètre seul : il arbitre le radar.
ImuState ProbeEngine::motionState(uint32_t now_ms) const noexcept {
    if (!imu_seen_ || (now_ms - last_imu_ms_) > cfg_.imu_stale_ms) {
        return ImuState::Unavailable;
    }
    // Secousse en attente devenue inexplicable (settleJolt() pas encore passé) : mouvement.
    const bool jolt_expired =
        jolt_pending_ && (now_ms - jolt_ms_) > cfg_.knock_jolt_window_ms;
    const uint32_t unstable_ms = jolt_expired ? last_motion_ms_ : last_unstable_ms_;
    return ((now_ms - unstable_ms) >= cfg_.imu_stable_hold_ms) ? ImuState::Stable
                                                              : ImuState::Moving;
}

bool ProbeEngine::isRadarLost(uint32_t now_ms) const noexcept {
    const uint32_t ref = has_radar_ ? last_radar_ms_ : origin_ms_;
    return !has_radar_ || (now_ms - ref) > cfg_.radar_timeout_ms;
}

void ProbeEngine::notifyTxStarted(uint32_t now_ms) noexcept {
    last_tx_ms_ = now_ms;
    has_tx_ = true;
}

void ProbeEngine::setRadarLink(RadarLink link) noexcept {
    if (link != link_) {
        clearRadarTracker(); // votes acquis sous l'ancien mode radar : périmés
        link_ = link;
    }
}

// Un coup très fort peut déplacer le niveau pendant quelques fenêtres, une panne le déplace
// pour de bon. Elle est reconnue bien avant que ses faux coups ne mûrissent.
void ProbeEngine::feedPiezoLevel(uint16_t level_counts) noexcept {
    const bool powered =
        level_counts >= cfg_.piezo_level_min && level_counts <= cfg_.piezo_level_max;
    if (powered == piezo_powered_) {
        level_doubt_ = 0U;
        return;
    }
    if (++level_doubt_ < cfg_.piezo_level_windows) {
        return;
    }
    level_doubt_ = 0U;
    piezo_powered_ = powered;
    if (!powered) {
        clearKnocks();
    }
}

void ProbeEngine::feedPiezoPeak(uint16_t peak_counts, uint32_t now_ms) noexcept {
    settleJolt(now_ms);
    if (!piezo_powered_) {
        piezo_above_ = false;
        return;
    }
    if (peak_counts > piezo_peak_since_tx_) {
        piezo_peak_since_tx_ = peak_counts;
    }
    const bool above = peak_counts >= cfg_.piezo_threshold;
    const bool rising = above && !piezo_above_;
    piezo_above_ = above;
    // Sonde en main ou IMU muet : impossible d'exclure un choc de la Sonde elle-même.
    if (!above || hand_.inHand() || motionState(now_ms) == ImuState::Unavailable) {
        return;
    }
    if (rising) {
        // Secousse encore en attente : c'était la vibration de ce coup, pas un mouvement.
        jolt_pending_ = false;
        if (!hasKnock() || (now_ms - last_knock_ms_) >= cfg_.knock_min_gap_ms) {
            addFreshKnock(now_ms, peak_counts);
            last_knock_ms_ = now_ms;
            knock_since_tx_ = true;
            return;
        }
    }
    if (fresh_count_ > 0U && peak_counts > fresh_[fresh_count_ - 1U].peak) {
        fresh_[fresh_count_ - 1U].peak = peak_counts; // le même coup continue
    }
}

void ProbeEngine::feedBleCount(uint16_t count, uint32_t) noexcept {
    ble_count_ = (count > 255U) ? 255U : static_cast<uint8_t>(count);
}

void ProbeEngine::clearRadarTracker() noexcept {
    radar_cls_ = AlertClass::None;
    radar_state_ = AlertState::Idle;
    radar_conf_ = 0U;
    radar_energy_ = false;
    positive_streak_ = 0U;
    absent_streak_ = 0U;
}

bool ProbeEngine::processRadar(const RadarReading& reading, uint32_t now_ms) noexcept {
    settleJolt(now_ms);
    // Reprise après coupure : les votes antérieurs sont périmés.
    if (has_radar_ && (now_ms - last_radar_ms_) > cfg_.radar_timeout_ms) {
        clearRadarTracker();
    }
    last_radar_ms_ = now_ms;
    has_radar_ = true;

    if (!reading.presence_update) {
        // Ligne ASCII « Range » : distance seule, aucun vote (une observation par cycle).
        last_reading_.timestamp_ms = reading.timestamp_ms;
        last_reading_.distance_cm = reading.distance_cm;
        last_reading_.has_distance = reading.has_distance;
        return false;
    }
    last_reading_ = reading;

    // Init LD2420 en cours, Sonde en mouvement ou secousse pas encore tranchée : aucune
    // lecture ne vote.
    if (link_ == RadarLink::Booting || jolt_pending_ ||
        motionState(now_ms) == ImuState::Moving) {
        return true;
    }

    // Absence explicite traitée AVANT TinyML : une trame d'absence aux énergies nulles
    // tomberait sinon dans la feuille « Static 99 % ».
    AlertClass cand = AlertClass::None;
    uint8_t conf = 0U;
    if (reading.state != RadarTargetState::None) {
        TinyMlResult r = classifyRadarReading(reading);
        if (!r.valid) {
            r = fallbackFromState(reading.state);
        }
        cand = toAlertClass(r.cls);
        conf = r.confidence_pct;
    }

    if (cand == AlertClass::None) {
        positive_streak_ = 0U;
        if (absent_streak_ < 255U) {
            ++absent_streak_;
        }
        if (absent_streak_ >= cfg_.clear_readings) {
            clearRadarTracker();
            absent_streak_ = cfg_.clear_readings;
        }
        return true;
    }

    absent_streak_ = 0U;
    if (cand == radar_cls_) {
        if (positive_streak_ < 255U) {
            ++positive_streak_;
        }
    } else {
        radar_cls_ = cand;
        positive_streak_ = 1U;
    }
    radar_energy_ = reading.has_gate_energies;
    if (!radar_energy_) {
        positive_streak_ = 0U; // mode texte : au plus Suspect, si longtemps qu'il dure
    }
    radar_conf_ = conf;
    radar_state_ = (positive_streak_ >= cfg_.confirm_readings) ? AlertState::Confirmed
                                                               : AlertState::Suspect;
    return true;
}

void ProbeEngine::addFreshKnock(uint32_t now_ms, uint16_t peak) noexcept {
    if (fresh_count_ == kMaxFreshKnocks) {
        --fresh_count_; // le plus ancien sort
        for (uint8_t i = 0U; i < fresh_count_; ++i) {
            fresh_[i] = fresh_[i + 1U];
        }
    }
    fresh_[fresh_count_++] = Knock{now_ms, peak};
}

// Coups frais devenus mûrs : acquis pour la fusion. Appelé à chaque bloc du gyroscope, donc
// indépendant de la cadence d'evaluate().
void ProbeEngine::settleKnocks(uint32_t now_ms) noexcept {
    if (hand_.doubtful()) {
        return; // une prise en main se dessine peut-être : la suite tranchera
    }
    uint8_t done = 0U;
    while (done < fresh_count_ && (now_ms - fresh_[done].ms) >= cfg_.knock_settle_ms) {
        const Knock& k = fresh_[done++];
        if (last_settled_.set) {
            const uint32_t gap_ms = k.ms - last_settled_.ms;
            if (gap_ms < cfg_.knock_rebound_ms && k.peak < settled_peak_ / 2U) {
                continue; // rebond du coup précédent
            }
            if (gap_ms <= cfg_.knock_window_ms) {
                last_pair_ = Stamp{k.ms, true};
            }
        }
        last_settled_ = Stamp{k.ms, true};
        settled_peak_ = k.peak;
    }
    fresh_count_ = static_cast<uint8_t>(fresh_count_ - done);
    for (uint8_t i = 0U; i < fresh_count_; ++i) {
        fresh_[i] = fresh_[i + done];
    }
}

ProbeDecision ProbeEngine::evaluate(uint32_t now_ms) noexcept {
    settleJolt(now_ms);
    // Radar perdu ou Sonde en mouvement : aucune présence figée.
    if (isRadarLost(now_ms) || motionState(now_ms) == ImuState::Moving) {
        clearRadarTracker();
    }
    // Un coup frais garde le précédent en mémoire : ils formeront peut-être une paire.
    if (fresh_count_ == 0U && !isRecent(last_settled_, now_ms)) {
        clearKnocks();
    }

    ProbeDecision d{};
    if (isRecent(last_pair_, now_ms)) {
        d.cls = AlertClass::StructuralKnock;
        d.state = AlertState::Confirmed;
        d.confidence_pct = kKnockDoubleConfidencePct;
        return d;
    }
    if (radar_state_ == AlertState::Confirmed) {
        d.cls = radar_cls_;
        d.state = AlertState::Confirmed;
        d.confidence_pct = radar_conf_;
        return d;
    }
    if (radar_state_ == AlertState::Suspect) {
        d.cls = radar_cls_;
        d.confidence_pct = radar_conf_;
        // Corroboration : radar en mode énergie + coup mûr.
        if (radar_energy_ && isRecent(last_settled_, now_ms)) {
            d.state = AlertState::Confirmed;
            d.confidence_pct = (radar_conf_ > kCorroboratedConfidencePct) ? radar_conf_
                                                                           : kCorroboratedConfidencePct;
        } else {
            d.state = AlertState::Suspect;
        }
        return d;
    }
    if (isRecent(last_settled_, now_ms)) {
        d.cls = AlertClass::StructuralKnock;
        d.state = AlertState::Suspect;
        d.confidence_pct = kKnockSingleConfidencePct;
    }
    return d;
}

bool ProbeEngine::poll(uint32_t now_ms, AlertFrameV2& out) noexcept {
    const ProbeDecision d = evaluate(now_ms);
    const bool alerting = (d.state != AlertState::Idle);
    // Première transition vers Confirmed (ou changement de classe confirmée) : émise
    // immédiatement, sans attendre le cooldown d'une trame Suspect précédente.
    const bool confirm_edge = (d.state == AlertState::Confirmed) &&
                              (sent_state_ != AlertState::Confirmed || sent_cls_ != d.cls);
    const uint32_t period = alerting ? cfg_.alert_cooldown_ms : cfg_.heartbeat_ms;
    const int32_t elapsed = static_cast<int32_t>(now_ms - last_tx_ms_);
    if (has_tx_ && !confirm_edge && elapsed < static_cast<int32_t>(period)) {
        return false;
    }

    const bool radar_lost = isRadarLost(now_ms);
    const bool dist_ok = !radar_lost && last_reading_.state != RadarTargetState::None &&
                         last_reading_.has_distance;
    AlertFrameV2 f{};
    f.type = static_cast<uint8_t>(alerting ? AlertFrameType::Alert : AlertFrameType::Heartbeat);
    f.seq = seq_;
    f.uptime_ms = now_ms;
    f.dist_cm = dist_ok ? last_reading_.distance_cm : kAlertDistUnknown;
    f.piezo_shock = piezo_peak_since_tx_;
    f.tinyml_class = static_cast<uint8_t>(d.cls);
    f.tinyml_state = static_cast<uint8_t>(d.state);
    f.confidence_pct = (d.confidence_pct > kAlertConfidenceMax) ? kAlertConfidenceMax
                                                                : d.confidence_pct;
    uint8_t flags = 0U;
    if (isImuStable(now_ms)) {
        flags |= kAlertFlagImuStable;
    }
    if (ble_count_ > 0U) {
        flags |= kAlertFlagBleDevices;
    }
    if (radar_lost) {
        flags |= kAlertFlagRadarLost;
    }
    if (knock_since_tx_) {
        flags |= kAlertFlagPiezoShock;
    }
    f.flags = flags;
    f.radar_state = radar_lost ? static_cast<uint8_t>(RadarTargetState::None)
                               : static_cast<uint8_t>(last_reading_.state);
    f.ble_count = ble_count_;
    f.node_id = node_id_;

    out = f;
    ++seq_;
    last_tx_ms_ = now_ms; // affiné par notifyTxStarted() au départ TX réel
    has_tx_ = true;
    sent_cls_ = d.cls;
    sent_state_ = d.state;
    piezo_peak_since_tx_ = 0U;
    knock_since_tx_ = false;
    return true;
}

} // namespace bs::core
