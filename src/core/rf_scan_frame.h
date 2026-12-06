#ifndef BLINDSTORM_CORE_RF_SCAN_FRAME_H
#define BLINDSTORM_CORE_RF_SCAN_FRAME_H

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "config.h"

namespace bs::core {

// ============================================================================
// Balayage RF passif à la demande (BLE + Wi-Fi 2,4 GHz) — trames dédiées.
// Indépendantes de la Trame d'alerte AlertFrameV2 (24 octets) et des messages
// tactiques FE 4D / FE 4E, qui restent inchangés. Little-endian, CRC-16/CCITT-FALSE
// identique à AlertFrameV2 (crc16CcittFalse).
//
// RfScanFrame — bilan Sonde -> Passerelle (LoRa) et Sonde -> téléphone (USB-OTG)
//  Off | Taille | Champ              | Description
// -----+--------+--------------------+-------------------------------------------
//   0  |   2    | magic              | 0xFE 0x4F
//   2  |   1    | node_id            | Sonde émettrice
//   3  |   1    | scan_seq           | Compteur de balayages (départ aléatoire au boot)
//   4  |   1    | flags              | kRfScanFlag* (bits 5..7 = 0)
//   5  |   1    | duration_s         | Durée réelle du balayage (s, saturée à 255)
//   6  |   1    | ble_count          | Appareils BLE >= -85 dBm (saturé à 255)
//   7  |   1    | ble_close_count    | Appareils BLE >= -68 dBm (<= ble_count)
//   8  |   1    | ble_max_rssi       | int8, RSSI BLE max (dBm), -127 si aucun
//   9  |   1    | wifi_clients       | Clients Wi-Fi uniques >= -85 dBm (hors AP)
//  10  |   1    | wifi_close_clients | Clients Wi-Fi >= -68 dBm (<= wifi_clients)
//  11  |   1    | wifi_max_rssi      | int8, RSSI client Wi-Fi max (dBm), -127 si aucun
//  12  |   1    | wifi_aps           | Points d'accès / hotspots uniques >= -85 dBm
//  13  |   1    | channels_scanned   | Canaux Wi-Fi réellement balayés (0..14)
//  14  |   2    | crc                | CRC-16/CCITT-FALSE sur les octets 0..13
//
// RfScanCmdFrame — commande QG -> Passerelle -> LoRa -> Sonde
//   0  |   2    | magic              | 0xFE 0x50
//   2  |   1    | target_node_id     | Sonde cible (0x00 = toutes)
//   3  |   1    | cmd_seq            | Compteur de commandes (départ aléatoire), répété à l'identique
//   4  |   1    | mode               | 0 = rapide (ch 1/6/11), 1 = complet (ch 1..11)
//   5  |   2    | crc                | CRC-16/CCITT-FALSE sur les octets 0..4
//
// RfScanRelay — USB de la Passerelle -> Station (même philosophie que FE 52)
//   0  |   2    | magic              | 0xFE 0x53
//   2  |   2    | rssi_dbm           | int16 LE, RSSI LoRa du paquet reçu
//   4  |   1    | snr_qdb            | int8, SNR en pas de 0,25 dB
//   5  |  16    | frame              | RfScanFrame recopiée telle quelle
//
// Lignes USB (texte + LF) :
//   téléphone -> Sonde      : « SCAN_RF », « SCAN_RF:FAST » (rapide), « SCAN_RF:FULL » (complet)
//   Station   -> Passerelle : « SCAN_RF:FAST », « SCAN_RF:FULL » (le simple « SCAN_RF » = rapide)
//
// Vie privée : aucune adresse MAC ni aucun SSID ne figure dans ces trames.
// ============================================================================

inline constexpr uint8_t kRfScanMagic0        = 0xFEU; // jamais une version d'AlertFrameV2 (2)
inline constexpr uint8_t kRfScanResultMagic1  = 0x4FU; // 'O'
inline constexpr uint8_t kRfScanCmdMagic1     = 0x50U; // 'P'
inline constexpr uint8_t kRfScanRelayMagic1   = 0x53U; // 'S'
inline constexpr uint8_t kRfScanBroadcastNode = 0x00U;

inline constexpr size_t kRfScanFrameSize       = 16U;
inline constexpr size_t kRfScanFrameCrcOffset  = 14U;
inline constexpr size_t kRfScanCmdFrameSize    = 7U;
inline constexpr size_t kRfScanCmdCrcOffset    = 5U;
inline constexpr size_t kRfScanRelayHeaderSize = 5U;
inline constexpr size_t kRfScanRelaySize       = kRfScanRelayHeaderSize + kRfScanFrameSize;

inline constexpr int8_t  kRfRssiNone       = -127; // aucun appareil observé
inline constexpr int8_t  kRfRssiMinDbm     = -85;  // seuil de comptage (~5-15 m en champ libre)
inline constexpr int8_t  kRfRssiCloseDbm   = -68;  // « très proche » (quelques mètres)
inline constexpr uint8_t kRfMaxWifiChannel = 14U;

inline constexpr uint8_t kRfScanFlagFull    = 1U << 0U; // mode complet (11 canaux)
inline constexpr uint8_t kRfScanFlagBleOk   = 1U << 1U; // phase BLE menée à terme
inline constexpr uint8_t kRfScanFlagWifiOk  = 1U << 2U; // Wi-Fi initialisé et au moins un canal balayé
inline constexpr uint8_t kRfScanFlagFromQg  = 1U << 3U; // déclenché par le QG (FE 50)
inline constexpr uint8_t kRfScanFlagPartial = 1U << 4U; // balayage interrompu / incomplet
inline constexpr uint8_t kRfScanFlagMask    = 0x1FU;

enum class RfScanMode : uint8_t {
    Fast = 0, // canaux 1/6/11, ~12 s
    Full = 1, // canaux 1..11, ~20 s
};
inline constexpr uint8_t kRfScanModeMax = static_cast<uint8_t>(RfScanMode::Full);

struct RfScanFrame {
    uint8_t node_id            = 0U;
    uint8_t scan_seq           = 0U;
    uint8_t flags              = 0U;
    uint8_t duration_s         = 0U;
    uint8_t ble_count          = 0U;
    uint8_t ble_close_count    = 0U;
    int8_t  ble_max_rssi       = kRfRssiNone;
    uint8_t wifi_clients       = 0U;
    uint8_t wifi_close_clients = 0U;
    int8_t  wifi_max_rssi      = kRfRssiNone;
    uint8_t wifi_aps           = 0U;
    uint8_t channels_scanned   = 0U;
    uint16_t crc               = 0U;
};

struct RfScanCmdFrame {
    uint8_t target_node_id = kRfScanBroadcastNode;
    uint8_t cmd_seq        = 0U;
    uint8_t mode           = static_cast<uint8_t>(RfScanMode::Fast);
    uint16_t crc           = 0U;
};

static_assert(kRfScanFrameSize <= bs::hw::kLoraRadioMaxPayloadBytes,
              "RfScanFrame must fit in the LoRa radio buffer");
static_assert(kRfScanFrameSize != 24U && kRfScanCmdFrameSize != 24U,
              "RF scan frames must never share AlertFrameV2's 24-byte length");
static_assert(kRfScanRelaySize == 21U, "RfScanRelay = 5-byte header + 16-byte frame");

enum class RfScanFrameStatus : uint8_t {
    Ok = 0,
    NullBuffer,
    BadLength,
    BadMagic,
    BadCrc,
    BadField,
};

/// Cohérence des champs : bits de flags réservés nuls, proches <= total,
/// canaux <= 14.
RfScanFrameStatus validateRfScanFrame(const RfScanFrame& frame) noexcept;

/// Sérialise `frame` (CRC recalculé, `frame.crc` ignoré) dans `out` (>= 16 octets).
RfScanFrameStatus encodeRfScanFrame(const RfScanFrame& frame, uint8_t* out,
                                    size_t out_capacity) noexcept;

/// Désérialise un bilan. Ordre des contrôles : buffer, taille, magic, CRC, champs.
/// `out` n'est modifié qu'en cas de succès.
RfScanFrameStatus decodeRfScanFrame(const uint8_t* data, size_t len, RfScanFrame& out) noexcept;

/// Sérialise une commande (mode 0 ou 1) dans `out` (>= 7 octets).
RfScanFrameStatus encodeRfScanCmd(const RfScanCmdFrame& cmd, uint8_t* out,
                                  size_t out_capacity) noexcept;

/// Désérialise une commande. Ordre : buffer, taille, magic, CRC, mode.
RfScanFrameStatus decodeRfScanCmd(const uint8_t* data, size_t len, RfScanCmdFrame& out) noexcept;

/// Vrai si `data` est un bilan FE 4F entièrement valide (aiguillage Passerelle).
bool isRfScanFrame(const uint8_t* data, size_t len) noexcept;
/// Vrai si `data` est une commande FE 50 entièrement valide.
bool isRfScanCmd(const uint8_t* data, size_t len) noexcept;

/// Enveloppe USB de la Passerelle (FE 53). Retourne la taille écrite (21), 0 si
/// `frame` n'est pas un bilan valide ou si `out` est trop petit.
size_t encodeRfScanRelay(const uint8_t* frame, size_t frame_len, int16_t rssi_dbm,
                         int8_t snr_qdb, uint8_t* out, size_t out_capacity) noexcept;

// ----------------------------------------------------------------------------
// Lignes de commande USB « SCAN_RF[:FAST|:FULL] » + LF (téléphone ou Station).
// Analyseur indépendant de TacticalCommandParser (« MSG: »), alimenté avec les
// mêmes octets : chacun ignore les lignes de l'autre.
// ----------------------------------------------------------------------------

class RfScanCommandParser {
public:
    static constexpr size_t kLineMax = 16U; // « SCAN_RF:FULL » + marge

    explicit RfScanCommandParser(uint32_t idle_reset_ms = bs::hw::kTacticalLineIdleMs) noexcept
        : idle_reset_ms_(idle_reset_ms) {}

    /// Consomme un octet. Vrai quand une ligne « SCAN_RF », « SCAN_RF:FAST » ou
    /// « SCAN_RF:FULL » vient de se terminer (mode() valide jusqu'au prochain appel).
    /// CR ignoré, espaces de fin tolérés ; toute autre ligne est ignorée. Une ligne
    /// plus longue que kLineMax, ou restée incomplète plus de `idle_reset_ms`, est
    /// abandonnée.
    bool feed(uint8_t byte, uint32_t now_ms) noexcept;

    RfScanMode mode() const noexcept { return mode_; }
    /// Lignes « SCAN_RF… » mal formées (suffixe inconnu).
    uint32_t rejectedLines() const noexcept { return rejected_; }

private:
    bool finishLine() noexcept;

    std::array<uint8_t, kLineMax> line_{};
    uint32_t idle_reset_ms_;
    uint32_t last_byte_ms_ = 0U;
    uint32_t rejected_ = 0U;
    size_t len_ = 0U;
    RfScanMode mode_ = RfScanMode::Fast;
    bool overflow_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_RF_SCAN_FRAME_H
