#ifndef BLINDSTORM_CORE_RF_SCAN_CORE_H
#define BLINDSTORM_CORE_RF_SCAN_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "core/rf_scan_frame.h"

namespace bs::core {

// ============================================================================
// Balayage RF passif à la demande — logique pure (zéro HAL, zéro heap).
//
//  - Analyse d'en-têtes 802.11 bruts (mode promiscuous) : Probe Request et
//    Data ToDS=1/FromDS=0 -> clients ; Beacon / Probe Response -> points d'accès.
//  - Déduplication par hachage FNV-1a 32 bits dans des tables statiques bornées :
//    aucune adresse MAC n'est copiée, seul son hachage (et le meilleur RSSI) reste
//    en RAM le temps du balayage, puis clear() efface tout par memset.
//  - Séquenceur RfScanSession : demandes (anti-spam), phases, construction du bilan.
// ============================================================================

/// FNV-1a 32 bits (offset 2166136261, premier 16777619).
uint32_t fnv1a32(const uint8_t* data, size_t len) noexcept;

/// Synthèse d'une table d'appareils : total, proches (>= kRfRssiCloseDbm) et RSSI max.
struct RfDeviceStats {
    uint8_t count = 0U;       // saturé à 255
    uint8_t close_count = 0U; // saturé à 255
    int8_t max_rssi = kRfRssiNone;
};

/// Table statique de hachages d'appareils avec le meilleur RSSI observé.
/// Pleine : un nouvel appareil est refusé (compté dans dropped()), les appareils
/// déjà connus restent mis à jour.
template <size_t N>
class RfDeviceTable {
public:
    static constexpr size_t kCapacity = N;

    bool contains(uint32_t hash) const noexcept { return find(hash) >= 0; }

    /// Mémorise `hash` ou relève son meilleur RSSI. Faux si la table est pleine.
    bool observe(uint32_t hash, int8_t rssi) noexcept {
        const int32_t i = find(hash);
        if (i >= 0) {
            if (rssi > best_[static_cast<size_t>(i)]) {
                best_[static_cast<size_t>(i)] = rssi;
            }
            return true;
        }
        if (size_ >= N) {
            ++dropped_;
            return false;
        }
        hash_[size_] = hash;
        best_[size_] = rssi;
        ++size_;
        return true;
    }

    size_t size() const noexcept { return size_; }
    uint32_t dropped() const noexcept { return dropped_; }
    uint32_t hashAt(size_t i) const noexcept { return hash_[i]; }
    int8_t bestAt(size_t i) const noexcept { return best_[i]; }

    /// Effacement complet de la RAM (vie privée).
    void clear() noexcept {
        memset(hash_, 0, sizeof(hash_));
        memset(best_, 0, sizeof(best_));
        size_ = 0U;
        dropped_ = 0U;
    }

    /// Vrai si tous les octets de la table sont nuls (tests d'effacement).
    bool isZeroed() const noexcept {
        for (size_t i = 0U; i < N; ++i) {
            if ((hash_[i] != 0U) || (best_[i] != 0)) {
                return false;
            }
        }
        return (size_ == 0U) && (dropped_ == 0U);
    }

private:
    int32_t find(uint32_t hash) const noexcept {
        for (size_t i = 0U; i < size_; ++i) {
            if (hash_[i] == hash) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    uint32_t hash_[N] = {};
    int8_t best_[N] = {};
    size_t size_ = 0U;
    uint32_t dropped_ = 0U;
};

/// Synthèse d'une table : appareils exclus par `exclude` (ex. points d'accès) ignorés.
template <size_t N, size_t M>
RfDeviceStats summarizeDevices(const RfDeviceTable<N>& table,
                               const RfDeviceTable<M>* exclude) noexcept {
    RfDeviceStats stats{};
    uint32_t count = 0U;
    uint32_t close = 0U;
    for (size_t i = 0U; i < table.size(); ++i) {
        if ((exclude != nullptr) && exclude->contains(table.hashAt(i))) {
            continue;
        }
        const int8_t best = table.bestAt(i);
        ++count;
        if (best >= kRfRssiCloseDbm) {
            ++close;
        }
        if (best > stats.max_rssi) {
            stats.max_rssi = best;
        }
    }
    stats.count = static_cast<uint8_t>((count > 255U) ? 255U : count);
    stats.close_count = static_cast<uint8_t>((close > 255U) ? 255U : close);
    return stats;
}

// ----------------------------------------------------------------------------
// BLE : comptage d'adresses publicitaires (hachées) au-dessus de -85 dBm.
// ----------------------------------------------------------------------------

class BleScanTally {
public:
    static constexpr size_t kSlots = 128U;

    /// Adresse BLE de 6 octets + RSSI. Faux si ignorée (lointaine, nulle) ou table pleine.
    bool observe(const uint8_t* addr6, int rssi_dbm) noexcept;
    size_t size() const noexcept { return table_.size(); }
    RfDeviceStats stats() const noexcept;
    void clear() noexcept { table_.clear(); }
    bool isZeroed() const noexcept { return table_.isZeroed(); }

private:
    RfDeviceTable<kSlots> table_;
};

// ----------------------------------------------------------------------------
// Wi-Fi : analyse d'en-têtes 802.11 (24 octets minimum).
// ----------------------------------------------------------------------------

enum class WifiFrameKind : uint8_t {
    Ignored = 0,     // trop courte, trop faible, autre type / sous-type, adresse de groupe
    ProbeRequest,    // client (addr2)
    Beacon,          // point d'accès (addr2, + addr3 si différente)
    ProbeResponse,   // point d'accès (addr2, + addr3 si différente)
    DataToAp,        // client (addr2) -> AP (addr1), ToDS=1 / FromDS=0
};

/// Synthèse Wi-Fi d'un balayage.
struct WifiScanSummary {
    uint8_t clients = 0U;       // clients uniques hors points d'accès
    uint8_t close_clients = 0U; // clients au meilleur RSSI >= -68 dBm
    int8_t max_rssi = kRfRssiNone;
    uint8_t aps = 0U;           // points d'accès uniques
};

class RfScanCore {
public:
    static constexpr size_t kApSlots = 64U;
    static constexpr size_t kClientSlots = 96U;
    static constexpr size_t kHeaderLen = 24U;

    /// Analyse une trame 802.11 brute (`len` octets lisibles, FCS exclue ou non).
    /// Ne lit jamais au-delà de `len` ni du 24e octet. Aucune copie d'adresse.
    WifiFrameKind ingest(const uint8_t* frame, size_t len, int8_t rssi_dbm) noexcept;

    /// Clients (hors hachages vus comme points d'accès), proches, RSSI max et AP.
    WifiScanSummary summarize() const noexcept;

    /// Efface entièrement les deux tables (memset).
    void clear() noexcept;

    size_t apEntries() const noexcept { return aps_.size(); }
    size_t clientEntries() const noexcept { return clients_.size(); }
    uint32_t dropped() const noexcept { return aps_.dropped() + clients_.dropped(); }
    bool isZeroed() const noexcept { return aps_.isZeroed() && clients_.isZeroed(); }

private:
    RfDeviceTable<kApSlots> aps_;
    RfDeviceTable<kClientSlots> clients_;
};

// ----------------------------------------------------------------------------
// Plans de canaux Wi-Fi (temps d'écoute par canal).
// ----------------------------------------------------------------------------

struct RfChannelSlot {
    uint8_t channel;
    uint16_t dwell_ms;
};

inline constexpr RfChannelSlot kRfFastPlan[] = {{1U, 2600U}, {6U, 2600U}, {11U, 2600U}};
inline constexpr RfChannelSlot kRfFullPlan[] = {
    {1U, 2200U}, {6U, 2200U}, {11U, 2200U}, {2U, 1100U}, {3U, 1100U}, {4U, 1100U},
    {5U, 1100U}, {7U, 1100U}, {8U, 1100U},  {9U, 1100U}, {10U, 1100U},
};

/// Nombre de canaux du plan.
size_t rfScanPlanLength(RfScanMode mode) noexcept;
/// Canal `index` du plan (index borné au dernier canal).
RfChannelSlot rfScanPlanSlot(RfScanMode mode, size_t index) noexcept;
/// Somme des temps d'écoute Wi-Fi du plan (ms).
uint32_t rfScanWifiPlanMs(RfScanMode mode) noexcept;
/// Fenêtre de scan BLE dédiée (ms).
uint32_t rfScanBleWindowMs(RfScanMode mode) noexcept;

// ----------------------------------------------------------------------------
// Séquenceur de balayage (Sonde) : WaitRadioIdle -> Ble -> Wifi -> Finish.
// ----------------------------------------------------------------------------

enum class RfScanPhase : uint8_t {
    Idle = 0,
    WaitRadioIdle, // fin d'un éventuel TX LoRa (borné)
    Ble,           // scan BLE dédié + drainage
    Wifi,          // promiscuous canal par canal
    Finish,        // Wi-Fi coupé, capteurs réactivés, bilan à émettre
};

enum class RfScanRequestResult : uint8_t {
    Accepted = 0,
    Busy,        // balayage déjà en cours
    CoolingDown, // moins de kRfScanCooldownMs après la fin du précédent
};

/// Résultats bruts des deux phases, assemblés en RfScanFrame par complete().
struct RfScanOutcome {
    bool ble_ok = false;
    RfDeviceStats ble{};
    bool wifi_ok = false;
    WifiScanSummary wifi{};
    uint8_t channels_scanned = 0U;
    bool partial = false;
};

class RfScanSession {
public:
    explicit RfScanSession(uint8_t node_id = 0U, uint8_t first_seq = 0U,
                           uint32_t cooldown_ms = bs::hw::kRfScanCooldownMs,
                           uint32_t radio_wait_ms = bs::hw::kRfScanRadioWaitMaxMs) noexcept
        : cooldown_ms_(cooldown_ms), radio_wait_ms_(radio_wait_ms), node_id_(node_id),
          seq_(first_seq) {}

    /// Demande de balayage (USB ou FE 50). Accepted : phase WaitRadioIdle.
    RfScanRequestResult request(RfScanMode mode, bool from_qg, uint32_t now_ms) noexcept;

    /// WaitRadioIdle : vrai (et passage en phase Ble) dès que la radio n'émet plus,
    /// ou après `radio_wait_ms` (l'émission en cours sera interrompue).
    bool radioReady(bool tx_busy, uint32_t now_ms) noexcept;
    void enterWifi() noexcept { phase_ = RfScanPhase::Wifi; }
    void enterFinish() noexcept { phase_ = RfScanPhase::Finish; }

    /// Construit le bilan (scan_seq courant, puis incrémenté), repasse en Idle et
    /// démarre le délai anti-rafale.
    RfScanFrame complete(const RfScanOutcome& outcome, uint32_t now_ms) noexcept;

    /// Vrai si `now_ms` dépasse le garde-fou de durée totale (balayage à interrompre).
    bool overdue(uint32_t now_ms) const noexcept;

    bool active() const noexcept { return phase_ != RfScanPhase::Idle; }
    RfScanPhase phase() const noexcept { return phase_; }
    RfScanMode mode() const noexcept { return mode_; }
    bool fromQg() const noexcept { return from_qg_; }
    uint8_t nextSeq() const noexcept { return seq_; }
    uint32_t elapsedMs(uint32_t now_ms) const noexcept { return now_ms - started_ms_; }

private:
    uint32_t cooldown_ms_;
    uint32_t radio_wait_ms_;
    uint32_t started_ms_ = 0U;
    uint32_t phase_ms_ = 0U;
    uint32_t ended_ms_ = 0U;
    uint8_t node_id_;
    uint8_t seq_;
    RfScanPhase phase_ = RfScanPhase::Idle;
    RfScanMode mode_ = RfScanMode::Fast;
    bool from_qg_ = false;
    bool has_ended_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_RF_SCAN_CORE_H
