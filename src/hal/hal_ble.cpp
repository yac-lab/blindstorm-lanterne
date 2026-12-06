#include "hal/hal_ble.h"

#include <Arduino.h>

#include "config.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

#if BS_FEAT_RF_PASSIVE_SCAN
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <BLEAdvertisedDevice.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#pragma GCC diagnostic pop
#endif

namespace bs::hal {

#if BS_FEAT_RF_PASSIVE_SCAN
namespace {
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
bs::core::BleScanTally g_tally; // hachages FNV-1a + meilleur RSSI, jamais d'adresse en clair

size_t tallySize() noexcept {
    portENTER_CRITICAL(&g_mux);
    const size_t n = g_tally.size();
    portEXIT_CRITICAL(&g_mux);
    return n;
}

void tallyClear() noexcept {
    portENTER_CRITICAL(&g_mux);
    g_tally.clear(); // vie privée : memset de la table
    portEXIT_CRITICAL(&g_mux);
}

class Collector : public BLEAdvertisedDeviceCallbacks {
public:
    void onResult(BLEAdvertisedDevice device) override {
        const int rssi = device.getRSSI();
        if (rssi < BleScanner::kBleRssiMinDbm) {
            return; // appareil lointain : non compté
        }
        const uint8_t* a = device.getAddress().getNative();
        portENTER_CRITICAL(&g_mux);
        (void)g_tally.observe(a, rssi); // hachage seul ; table pleine : appareil ignoré
        portEXIT_CRITICAL(&g_mux);
    }
};
Collector g_collector;
BLEScan* g_scan = nullptr;
} // namespace
#endif

HalStatus BleScanner::begin() noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    BLEDevice::init("");
    g_scan = BLEDevice::getScan();
    if (g_scan == nullptr) {
        return HalStatus::BUS_ERR;
    }
    g_scan->setAdvertisedDeviceCallbacks(&g_collector, false);
    g_scan->setActiveScan(false); // passif : aucune requête émise
    g_scan->setInterval(100U);
    g_scan->setWindow(99U);
    ready_ = true;
    next_scan_ms_ = millis() + 5000U;
    return HalStatus::OK;
#else
    return HalStatus::DISABLED;
#endif
}

bool BleScanner::drainDone(uint32_t now_ms) noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    // La tâche hôte NimBLE peut encore exécuter un onResult() juste après stop() :
    // on ne libère les résultats qu'une fois la pile réellement au repos.
    if (static_cast<int32_t>(now_ms - drain_until_ms_) < 0 || g_scan->isScanning()) {
        return false;
    }
    g_scan->clearResults(); // libère les résultats retenus par la pile BLE
    tallyClear();
    draining_ = false;
    return true;
#else
    (void)now_ms;
    return true;
#endif
}

bool BleScanner::poll(uint32_t now_ms, bool allow_start, uint16_t& count) noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!ready_ || dedicated_mode_) {
        return false; // balayage à la demande : pollDedicated() pilote la pile
    }
    if (draining_) {
        (void)drainDone(now_ms);
        return false;
    }
    if (scanning_) {
        if (g_scan->isScanning()) {
            const bool expired = static_cast<int32_t>(now_ms - scan_end_ms_) >= 0;
            if (!expired && tallySize() < kBleMaxResults) {
                return false;
            }
            g_scan->stop(); // borne durée / nombre de résultats atteinte
        }
        scanning_ = false;
        // Lissage : max des deux derniers scans. Un appareil qui émet par intermittence
        // et manque une fenêtre de 1,5 s ne fait pas retomber le compte à 0.
        const size_t raw = tallySize();
        const uint16_t scan_count =
            static_cast<uint16_t>((raw > kBleMaxResults) ? kBleMaxResults : raw);
        count = (scan_count > prev_scan_count_) ? scan_count : prev_scan_count_;
        prev_scan_count_ = scan_count;
        draining_ = true;
        drain_until_ms_ = now_ms + kBleDrainMs;
        next_scan_ms_ = now_ms + kBleScanPeriodMs;
        return true;
    }
    if (allow_start && !paused_ && static_cast<int32_t>(now_ms - next_scan_ms_) >= 0) {
        tallyClear();
        scan_end_ms_ = now_ms + kBleScanWindowMs;
        scanning_ = g_scan->start(kBleScanDurationS, nullptr, false); // non bloquant
        if (!scanning_) {
            next_scan_ms_ = now_ms + kBleScanPeriodMs;
        }
    }
#else
    (void)now_ms;
    (void)allow_start;
    (void)count;
#endif
    return false;
}

bool BleScanner::pausePeriodic(uint32_t now_ms) noexcept {
    paused_ = true;
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!ready_) {
        return true;
    }
    if (scanning_ && !dedicated_mode_) {
        if (g_scan->isScanning()) {
            g_scan->stop(); // scan périodique écourté : aucun compte publié
        }
        scanning_ = false;
        draining_ = true;
        drain_until_ms_ = now_ms + bs::hw::kRfScanBleDrainMs;
    }
    if (draining_ && !dedicated_mode_) {
        return drainDone(now_ms);
    }
    return !scanning_ && !draining_;
#else
    (void)now_ms;
    return true;
#endif
}

void BleScanner::resumePeriodic(uint32_t now_ms) noexcept {
    paused_ = false;
    next_scan_ms_ = now_ms + kBleScanPeriodMs;
}

bool BleScanner::startDedicated(uint32_t now_ms, uint32_t window_ms) noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!ready_ || scanning_ || draining_) {
        return false;
    }
    tallyClear();
    dedicated_ = bs::core::RfDeviceStats{};
    const uint32_t duration_s = (window_ms / 1000U) + 2U; // plafond pile > borne réelle
    scan_end_ms_ = now_ms + window_ms;
    scanning_ = g_scan->start(duration_s, nullptr, false); // non bloquant
    dedicated_mode_ = scanning_;
    return scanning_;
#else
    (void)now_ms;
    (void)window_ms;
    return false;
#endif
}

bool BleScanner::pollDedicated(uint32_t now_ms, bs::core::RfDeviceStats& out) noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!dedicated_mode_) {
        return false;
    }
    if (scanning_) {
        if (g_scan->isScanning() && static_cast<int32_t>(now_ms - scan_end_ms_) < 0) {
            return false;
        }
        if (g_scan->isScanning()) {
            g_scan->stop();
        }
        scanning_ = false;
        portENTER_CRITICAL(&g_mux);
        dedicated_ = g_tally.stats();
        portEXIT_CRITICAL(&g_mux);
        draining_ = true;
        drain_until_ms_ = now_ms + bs::hw::kRfScanBleDrainMs;
        return false;
    }
    if (draining_ && !drainDone(now_ms)) {
        return false;
    }
    out = dedicated_;
    dedicated_ = bs::core::RfDeviceStats{};
    dedicated_mode_ = false;
    return true;
#else
    (void)now_ms;
    (void)out;
    return false;
#endif
}

void BleScanner::abortDedicated() noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!dedicated_mode_) {
        return;
    }
    if (g_scan->isScanning()) {
        g_scan->stop();
    }
    // Pas d'attente ici : le drainage complet (clearResults) reprend au prochain poll().
    scanning_ = false;
    draining_ = true;
    drain_until_ms_ = millis() + bs::hw::kRfScanBleDrainMs;
    dedicated_ = bs::core::RfDeviceStats{};
    dedicated_mode_ = false;
#endif
}

} // namespace bs::hal
