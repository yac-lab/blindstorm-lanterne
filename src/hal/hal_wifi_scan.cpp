#include "hal/hal_wifi_scan.h"

#include "config.h"

#define BS_WIFI_SCAN_ACTIVE ((BS_NODE_ROLE == BS_ROLE_PROBE) && BS_FEAT_RF_PASSIVE_SCAN)

#if BS_WIFI_SCAN_ACTIVE
#include <Arduino.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#endif

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

#if BS_WIFI_SCAN_ACTIVE
namespace {

constexpr size_t kFcsLen = 4U; // sig_len inclut la FCS 802.11

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
bs::core::RfScanCore g_core; // tables statiques (hachages FNV-1a + meilleur RSSI)
bool g_accept = false;       // protégé par g_mux

// Tâche Wi-Fi (pas une ISR) : aucun appel bloquant, aucune allocation, aucune copie
// d'adresse. Seul l'en-tête (24 octets) est lu, sous une section critique très courte.
void onPromiscuous(void* buf, wifi_promiscuous_pkt_type_t type) {
    if ((buf == nullptr) || ((type != WIFI_PKT_MGMT) && (type != WIFI_PKT_DATA))) {
        return;
    }
    const auto* pkt = static_cast<const wifi_promiscuous_pkt_t*>(buf);
    const int8_t rssi = static_cast<int8_t>(pkt->rx_ctrl.rssi);
    if (rssi < bs::core::kRfRssiMinDbm) {
        return; // rejet hors section critique
    }
    const size_t sig_len = pkt->rx_ctrl.sig_len;
    const size_t len = (sig_len > kFcsLen) ? (sig_len - kFcsLen) : 0U;
    portENTER_CRITICAL(&g_mux);
    if (g_accept) {
        (void)g_core.ingest(pkt->payload, len, rssi);
    }
    portEXIT_CRITICAL(&g_mux);
}

bool tolerated(esp_err_t err) noexcept {
    return (err == ESP_OK) || (err == ESP_ERR_INVALID_STATE); // déjà initialisé
}

} // namespace

bool WifiPassiveScanner::start(bs::core::RfScanMode mode, uint32_t now_ms) noexcept {
    shutdown(); // état propre, même après un arrêt incomplet
    mode_ = mode;
    plan_len_ = static_cast<uint8_t>(bs::core::rfScanPlanLength(mode));
    index_ = 0U;
    scanned_ = 0U;
    channel_error_ = false;
    portENTER_CRITICAL(&g_mux);
    g_accept = false;
    g_core.clear();
    portEXIT_CRITICAL(&g_mux);

    if (!tolerated(esp_netif_init()) || !tolerated(esp_event_loop_create_default())) {
        return false;
    }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
#pragma GCC diagnostic pop
    cfg.nvs_enable = 0; // aucune écriture en flash (stockage RAM)
    if (esp_wifi_init(&cfg) != ESP_OK) {
        return false;
    }
    driver_up_ = true;
    wifi_promiscuous_filter_t filter{};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
    const uint8_t first = bs::core::rfScanPlanSlot(mode, 0U).channel;
    const bool ok = (esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK) &&
                    (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) &&
                    (esp_wifi_start() == ESP_OK) && (esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK) &&
                    (esp_wifi_set_promiscuous_filter(&filter) == ESP_OK) &&
                    (esp_wifi_set_promiscuous_rx_cb(&onPromiscuous) == ESP_OK) &&
                    (esp_wifi_set_promiscuous(true) == ESP_OK) &&
                    (esp_wifi_set_channel(first, WIFI_SECOND_CHAN_NONE) == ESP_OK);
    if (!ok) {
        shutdown();
        return false;
    }
    portENTER_CRITICAL(&g_mux);
    g_accept = true;
    portEXIT_CRITICAL(&g_mux);
    running_ = true;
    slot_end_ms_ = now_ms + bs::core::rfScanPlanSlot(mode, 0U).dwell_ms;
    return true;
}

bool WifiPassiveScanner::poll(uint32_t now_ms) noexcept {
    if (!running_) {
        return true;
    }
    if (static_cast<int32_t>(now_ms - slot_end_ms_) < 0) {
        return false;
    }
    ++scanned_; // canal courant écouté pendant tout son créneau
    if ((index_ + 1U) >= plan_len_) {
        return true;
    }
    ++index_;
    const bs::core::RfChannelSlot slot = bs::core::rfScanPlanSlot(mode_, index_);
    if (esp_wifi_set_channel(slot.channel, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        channel_error_ = true;
        return true;
    }
    slot_end_ms_ = now_ms + slot.dwell_ms;
    return false;
}

WifiScanResult WifiPassiveScanner::stop(bool interrupted) noexcept {
    const bool was_running = running_;
    shutdown(); // promiscuous(false) -> stop -> deinit
    WifiScanResult result{};
    portENTER_CRITICAL(&g_mux);
    g_accept = false;
    result.summary = g_core.summarize();
    g_core.clear(); // vie privée : aucun hachage conservé après le balayage
    portEXIT_CRITICAL(&g_mux);
    result.channels_scanned = scanned_;
    result.ok = was_running && (scanned_ > 0U);
    result.partial = was_running && (interrupted || channel_error_ || (scanned_ < plan_len_));
    return result;
}

void WifiPassiveScanner::shutdown() noexcept {
    portENTER_CRITICAL(&g_mux);
    g_accept = false;
    portEXIT_CRITICAL(&g_mux);
    if (driver_up_) {
        (void)esp_wifi_set_promiscuous(false);
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        driver_up_ = false;
    }
    running_ = false;
}

#else // Passerelle ou repérage RF désactivé : Wi-Fi jamais initialisé.

bool WifiPassiveScanner::start(bs::core::RfScanMode mode, uint32_t now_ms) noexcept {
    (void)mode;
    (void)now_ms;
    return false;
}

bool WifiPassiveScanner::poll(uint32_t now_ms) noexcept {
    (void)now_ms;
    return true;
}

WifiScanResult WifiPassiveScanner::stop(bool interrupted) noexcept {
    (void)interrupted;
    return WifiScanResult{};
}

void WifiPassiveScanner::shutdown() noexcept {}

#endif

} // namespace bs::hal
