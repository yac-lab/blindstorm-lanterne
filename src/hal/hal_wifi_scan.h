#ifndef BLINDSTORM_HAL_WIFI_SCAN_H
#define BLINDSTORM_HAL_WIFI_SCAN_H

#include <stddef.h>
#include <stdint.h>

#include "core/rf_scan_core.h"
#include "core/rf_scan_frame.h"

namespace bs::hal {

/// Résultat de la phase Wi-Fi d'un balayage à la demande.
struct WifiScanResult {
    bs::core::WifiScanSummary summary{};
    uint8_t channels_scanned = 0U;
    bool ok = false;      // pilote initialisé, promiscuous actif, au moins un canal balayé
    bool partial = false; // arrêt avant la fin du plan de canaux
};

/// Wi-Fi 2,4 GHz en écoute passive (promiscuous, réception seule), Sonde uniquement.
/// Le pilote Wi-Fi reste ENTIÈREMENT éteint hors balayage : start() l'initialise
/// (STA sans connexion, stockage RAM, économie d'énergie coupée, filtre MGMT|DATA),
/// poll() saute de canal sans bloquer, stop() coupe promiscuous -> stop -> deinit,
/// récupère la synthèse puis efface les tables (memset). Aucune adresse MAC ni aucun
/// SSID n'est copié : le callback ne transmet que l'en-tête au hachage FNV-1a.
/// Exception contrôlée (CODING_STANDARDS §2.1) : le pilote ESP-IDF alloue sa mémoire
/// à l'init et la rend au deinit, hors boucle d'acquisition (capteurs en veille).
class WifiPassiveScanner {
public:
    /// Initialise le Wi-Fi et commence au premier canal du plan. Faux en cas d'échec
    /// (le pilote est alors déjà recoupé proprement).
    bool start(bs::core::RfScanMode mode, uint32_t now_ms) noexcept;
    /// Vrai quand le plan de canaux est terminé (ou en cas d'erreur de canal).
    bool poll(uint32_t now_ms) noexcept;
    /// Coupe le Wi-Fi et rend la synthèse ; sans effet si rien n'a démarré.
    /// `interrupted` : arrêt imposé (garde-fou) avant la fin du plan.
    WifiScanResult stop(bool interrupted) noexcept;

    bool running() const noexcept { return running_; }
    /// Rang (1..n) du canal en cours et taille du plan, pour l'affichage OLED.
    uint8_t channelRank() const noexcept { return static_cast<uint8_t>(index_ + 1U); }
    uint8_t planLength() const noexcept { return plan_len_; }

private:
    void shutdown() noexcept;

    uint32_t slot_end_ms_ = 0U;
    bs::core::RfScanMode mode_ = bs::core::RfScanMode::Fast;
    uint8_t index_ = 0U;
    uint8_t plan_len_ = 0U;
    uint8_t scanned_ = 0U;
    bool running_ = false;
    bool driver_up_ = false;
    bool channel_error_ = false;
};

} // namespace bs::hal

#endif // BLINDSTORM_HAL_WIFI_SCAN_H
