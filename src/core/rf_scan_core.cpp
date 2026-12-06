#include "core/rf_scan_core.h"

namespace bs::core {

namespace {

constexpr uint32_t kFnvOffset = 2166136261U;
constexpr uint32_t kFnvPrime = 16777619U;
constexpr size_t kMacLen = 6U;
constexpr size_t kAddr1 = 4U;
constexpr size_t kAddr2 = 10U;
constexpr size_t kAddr3 = 16U;

constexpr uint8_t kTypeMgmt = 0U;
constexpr uint8_t kTypeData = 2U;
constexpr uint8_t kSubProbeReq = 0x04U;
constexpr uint8_t kSubProbeResp = 0x05U;
constexpr uint8_t kSubBeacon = 0x08U;
constexpr uint8_t kToDs = 0x01U;
constexpr uint8_t kFromDs = 0x02U;

/// Adresse de groupe (bit I/G) ou nulle : jamais un émetteur réel.
bool isUnicast(const uint8_t* mac) noexcept {
    if ((mac[0] & 0x01U) != 0U) {
        return false;
    }
    for (size_t i = 0U; i < kMacLen; ++i) {
        if (mac[i] != 0U) {
            return true;
        }
    }
    return false;
}

uint8_t saturate(uint32_t value) noexcept {
    return static_cast<uint8_t>((value > 255U) ? 255U : value);
}

} // namespace

uint32_t fnv1a32(const uint8_t* data, size_t len) noexcept {
    uint32_t hash = kFnvOffset;
    if (data == nullptr) {
        return hash;
    }
    for (size_t i = 0U; i < len; ++i) {
        hash ^= data[i];
        hash *= kFnvPrime;
    }
    return hash;
}

// ----------------------------------------------------------------------------
// BleScanTally
// ----------------------------------------------------------------------------

bool BleScanTally::observe(const uint8_t* addr6, int rssi_dbm) noexcept {
    if ((addr6 == nullptr) || (rssi_dbm < kRfRssiMinDbm)) {
        return false; // appareil lointain : non compté
    }
    const int8_t rssi = static_cast<int8_t>((rssi_dbm > 127) ? 127 : rssi_dbm);
    return table_.observe(fnv1a32(addr6, kMacLen), rssi);
}

RfDeviceStats BleScanTally::stats() const noexcept {
    return summarizeDevices<kSlots, kSlots>(table_, nullptr);
}

// ----------------------------------------------------------------------------
// RfScanCore
// ----------------------------------------------------------------------------

WifiFrameKind RfScanCore::ingest(const uint8_t* frame, size_t len, int8_t rssi_dbm) noexcept {
    if ((frame == nullptr) || (len < kHeaderLen) || (rssi_dbm < kRfRssiMinDbm)) {
        return WifiFrameKind::Ignored;
    }
    const uint8_t fc0 = frame[0];
    const uint8_t fc1 = frame[1];
    if ((fc0 & 0x03U) != 0U) {
        return WifiFrameKind::Ignored; // version de protocole inconnue
    }
    const uint8_t type = static_cast<uint8_t>((fc0 >> 2U) & 0x03U);
    const uint8_t subtype = static_cast<uint8_t>((fc0 >> 4U) & 0x0FU);
    const uint8_t* addr1 = &frame[kAddr1];
    const uint8_t* addr2 = &frame[kAddr2];
    const uint8_t* addr3 = &frame[kAddr3];

    if (type == kTypeMgmt) {
        if (!isUnicast(addr2)) {
            return WifiFrameKind::Ignored;
        }
        if (subtype == kSubProbeReq) {
            (void)clients_.observe(fnv1a32(addr2, kMacLen), rssi_dbm);
            return WifiFrameKind::ProbeRequest;
        }
        if ((subtype == kSubBeacon) || (subtype == kSubProbeResp)) {
            (void)aps_.observe(fnv1a32(addr2, kMacLen), rssi_dbm);
            if ((memcmp(addr2, addr3, kMacLen) != 0) && isUnicast(addr3)) {
                (void)aps_.observe(fnv1a32(addr3, kMacLen), rssi_dbm);
            }
            return (subtype == kSubBeacon) ? WifiFrameKind::Beacon : WifiFrameKind::ProbeResponse;
        }
        return WifiFrameKind::Ignored;
    }
    if (type == kTypeData) {
        // Seul le sens station -> AP (ToDS=1, FromDS=0) désigne un client émetteur :
        // FromDS=1 (descendant AP ou WDS) et ToDS=0 (IBSS) sont ignorés.
        if (((fc1 & kToDs) == 0U) || ((fc1 & kFromDs) != 0U) || !isUnicast(addr2)) {
            return WifiFrameKind::Ignored;
        }
        (void)clients_.observe(fnv1a32(addr2, kMacLen), rssi_dbm);
        if (isUnicast(addr1)) {
            (void)aps_.observe(fnv1a32(addr1, kMacLen), rssi_dbm);
        }
        return WifiFrameKind::DataToAp;
    }
    return WifiFrameKind::Ignored; // contrôle (ACK, RTS…) ou extension
}

WifiScanSummary RfScanCore::summarize() const noexcept {
    // Un hachage vu comme point d'accès n'est jamais compté comme client : un routeur
    // (ou un répéteur) ne gonfle pas le nombre d'appareils de victimes potentielles.
    const RfDeviceStats clients = summarizeDevices(clients_, &aps_);
    WifiScanSummary summary{};
    summary.clients = clients.count;
    summary.close_clients = clients.close_count;
    summary.max_rssi = clients.max_rssi;
    summary.aps = saturate(static_cast<uint32_t>(aps_.size()));
    return summary;
}

void RfScanCore::clear() noexcept {
    aps_.clear();
    clients_.clear();
}

// ----------------------------------------------------------------------------
// Plans de canaux
// ----------------------------------------------------------------------------

size_t rfScanPlanLength(RfScanMode mode) noexcept {
    return (mode == RfScanMode::Full) ? (sizeof(kRfFullPlan) / sizeof(kRfFullPlan[0]))
                                      : (sizeof(kRfFastPlan) / sizeof(kRfFastPlan[0]));
}

RfChannelSlot rfScanPlanSlot(RfScanMode mode, size_t index) noexcept {
    const size_t n = rfScanPlanLength(mode);
    const size_t i = (index < n) ? index : (n - 1U);
    return (mode == RfScanMode::Full) ? kRfFullPlan[i] : kRfFastPlan[i];
}

uint32_t rfScanWifiPlanMs(RfScanMode mode) noexcept {
    uint32_t total = 0U;
    for (size_t i = 0U; i < rfScanPlanLength(mode); ++i) {
        total += rfScanPlanSlot(mode, i).dwell_ms;
    }
    return total;
}

uint32_t rfScanBleWindowMs(RfScanMode mode) noexcept {
    return (mode == RfScanMode::Full) ? bs::hw::kRfScanBleFullMs : bs::hw::kRfScanBleFastMs;
}

// ----------------------------------------------------------------------------
// RfScanSession
// ----------------------------------------------------------------------------

RfScanRequestResult RfScanSession::request(RfScanMode mode, bool from_qg,
                                           uint32_t now_ms) noexcept {
    if (phase_ != RfScanPhase::Idle) {
        return RfScanRequestResult::Busy;
    }
    if (has_ended_ && ((now_ms - ended_ms_) < cooldown_ms_)) {
        return RfScanRequestResult::CoolingDown;
    }
    mode_ = mode;
    from_qg_ = from_qg;
    started_ms_ = now_ms;
    phase_ms_ = now_ms;
    phase_ = RfScanPhase::WaitRadioIdle;
    return RfScanRequestResult::Accepted;
}

bool RfScanSession::radioReady(bool tx_busy, uint32_t now_ms) noexcept {
    if (phase_ != RfScanPhase::WaitRadioIdle) {
        return phase_ != RfScanPhase::Idle;
    }
    if (tx_busy && ((now_ms - phase_ms_) < radio_wait_ms_)) {
        return false;
    }
    phase_ = RfScanPhase::Ble;
    phase_ms_ = now_ms;
    return true;
}

bool RfScanSession::overdue(uint32_t now_ms) const noexcept {
    return (phase_ != RfScanPhase::Idle) &&
           ((now_ms - started_ms_) >= bs::hw::kRfScanMaxDurationMs);
}

RfScanFrame RfScanSession::complete(const RfScanOutcome& outcome, uint32_t now_ms) noexcept {
    RfScanFrame frame{};
    frame.node_id = node_id_;
    frame.scan_seq = seq_++;
    uint8_t flags = 0U;
    if (mode_ == RfScanMode::Full) {
        flags = static_cast<uint8_t>(flags | kRfScanFlagFull);
    }
    if (outcome.ble_ok) {
        flags = static_cast<uint8_t>(flags | kRfScanFlagBleOk);
    }
    const bool wifi_ok = outcome.wifi_ok && (outcome.channels_scanned > 0U);
    if (wifi_ok) {
        flags = static_cast<uint8_t>(flags | kRfScanFlagWifiOk);
    }
    if (from_qg_) {
        flags = static_cast<uint8_t>(flags | kRfScanFlagFromQg);
    }
    // Wi-Fi indisponible : signalé par l'absence de kRfScanFlagWifiOk seule ; partiel =
    // balayage interrompu (garde-fou, erreur de canal) ou plan de canaux incomplet.
    if (outcome.partial || (wifi_ok && (outcome.channels_scanned < rfScanPlanLength(mode_)))) {
        flags = static_cast<uint8_t>(flags | kRfScanFlagPartial);
    }
    frame.flags = flags;
    // Durée arrondie à la seconde la plus proche.
    frame.duration_s = saturate(((now_ms - started_ms_) + 500U) / 1000U);
    if (outcome.ble_ok) {
        frame.ble_count = outcome.ble.count;
        frame.ble_close_count = (outcome.ble.close_count > outcome.ble.count)
                                    ? outcome.ble.count
                                    : outcome.ble.close_count;
        frame.ble_max_rssi = (outcome.ble.count == 0U) ? kRfRssiNone : outcome.ble.max_rssi;
    }
    if (wifi_ok) {
        frame.wifi_clients = outcome.wifi.clients;
        frame.wifi_close_clients = (outcome.wifi.close_clients > outcome.wifi.clients)
                                       ? outcome.wifi.clients
                                       : outcome.wifi.close_clients;
        frame.wifi_max_rssi = (outcome.wifi.clients == 0U) ? kRfRssiNone : outcome.wifi.max_rssi;
        frame.wifi_aps = outcome.wifi.aps;
    }
    frame.channels_scanned = (outcome.channels_scanned > kRfMaxWifiChannel)
                                 ? kRfMaxWifiChannel
                                 : outcome.channels_scanned;
    phase_ = RfScanPhase::Idle;
    ended_ms_ = now_ms;
    has_ended_ = true;
    return frame;
}

} // namespace bs::core
