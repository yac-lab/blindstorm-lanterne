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
#include <string.h>
#endif

namespace bs::hal {

#if BS_FEAT_RF_PASSIVE_SCAN
namespace {
constexpr uint16_t kMaxDevices = BleScanner::kBleMaxResults;
uint8_t g_addr[kMaxDevices][6];
volatile uint16_t g_count = 0U;

class Collector : public BLEAdvertisedDeviceCallbacks {
public:
    void onResult(BLEAdvertisedDevice device) override {
        if (device.getRSSI() < BleScanner::kBleRssiMinDbm) {
            return; // appareil lointain : non compté
        }
        const uint8_t* a = device.getAddress().getNative();
        const uint16_t n = g_count;
        for (uint16_t i = 0U; i < n; ++i) {
            if (memcmp(g_addr[i], a, 6U) == 0) {
                return;
            }
        }
        if (n < kMaxDevices) {
            memcpy(g_addr[n], a, 6U);
            g_count = static_cast<uint16_t>(n + 1U);
        }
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

bool BleScanner::poll(uint32_t now_ms, bool allow_start, uint16_t& count) noexcept {
#if BS_FEAT_RF_PASSIVE_SCAN
    if (!ready_) {
        return false;
    }
    if (draining_) {
        // La tâche hôte NimBLE peut encore exécuter un onResult() juste après stop() :
        // on ne libère les résultats qu'une fois la pile réellement au repos.
        if (static_cast<int32_t>(now_ms - drain_until_ms_) < 0 || g_scan->isScanning()) {
            return false;
        }
        g_scan->clearResults(); // libère les résultats retenus par la pile BLE
        memset(g_addr, 0, sizeof(g_addr)); // vie privée : aucune adresse conservée
        draining_ = false;
        return false;
    }
    if (scanning_) {
        if (g_scan->isScanning()) {
            const bool expired = static_cast<int32_t>(now_ms - scan_end_ms_) >= 0;
            if (!expired && g_count < kMaxDevices) {
                return false;
            }
            g_scan->stop(); // borne durée / nombre de résultats atteinte
        }
        scanning_ = false;
        // Lissage : max des deux derniers scans. Un appareil qui émet par intermittence
        // et manque une fenêtre de 1,5 s ne fait pas retomber le compte à 0.
        const uint16_t scan_count = g_count;
        count = (scan_count > prev_scan_count_) ? scan_count : prev_scan_count_;
        prev_scan_count_ = scan_count;
        draining_ = true;
        drain_until_ms_ = now_ms + kBleDrainMs;
        next_scan_ms_ = now_ms + kBleScanPeriodMs;
        return true;
    }
    if (allow_start && static_cast<int32_t>(now_ms - next_scan_ms_) >= 0) {
        g_count = 0U;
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

} // namespace bs::hal
