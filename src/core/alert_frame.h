#ifndef BLINDSTORM_CORE_ALERT_FRAME_H
#define BLINDSTORM_CORE_ALERT_FRAME_H

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "config.h"

namespace bs::core {

// ============================================================================
// Trame d'alerte AlertFrameV2 — Sonde -> Passerelle (LoRa 915 MHz)
//
// Nous sérialisons octet par octet en little-endian : la disposition filaire
// ne dépend ni du padding du compilateur ni de l'endianness de l'hôte.
// Le décodeur Python de la Station doit refléter exactement cette table.
//
//  Off | Taille | Champ           | Description
// -----+--------+-----------------+------------------------------------------
//   0  |   1    | version         | kAlertFrameVersion (2)
//   1  |   1    | type            | AlertFrameType
//   2  |   2    | seq             | Compteur de séquence (wrap 0xFFFF -> 0)
//   4  |   4    | uptime_ms       | now_ms de la Sonde à l'émission
//   8  |   2    | dist_cm         | Distance radar LD2420 (kAlertDistUnknown si absente)
//  10  |   2    | piezo_shock     | Crête crête piézo de la fenêtre (comptes ADC)
//  12  |   1    | tinyml_class    | AlertClass (sortie du classifieur TinyML)
//  13  |   1    | tinyml_state    | AlertState (machine d'états de confirmation)
//  14  |   1    | confidence_pct  | Confiance TinyML 0..100 %
//  15  |   1    | flags           | kAlertFlag* (bits non définis = 0)
//  16  |   1    | radar_state     | RadarTargetState (0..3)
//  17  |   1    | ble_count       | Appareils vus au dernier Repérage RF passif (saturé à 255)
//  18  |   1    | node_id         | Identifiant de la Sonde
//  19  |   3    | reserved        | Émis à 0, ignorés au décodage
//  22  |   2    | crc             | CRC-16/CCITT-FALSE sur les octets 0..21
// ============================================================================

inline constexpr uint8_t  kAlertFrameVersion   = 2U;
inline constexpr size_t   kAlertFrameSize      = 24U;
inline constexpr size_t   kAlertFrameCrcOffset = 22U;
inline constexpr uint16_t kAlertDistUnknown    = 0xFFFFU;
inline constexpr uint8_t  kAlertConfidenceMax  = 100U;

inline constexpr uint8_t kAlertFlagImuStable     = 1U << 0U; // MPU-6050 : Sonde immobile (mesure fiable)
inline constexpr uint8_t kAlertFlagBleDevices    = 1U << 1U; // Repérage RF passif : >= 1 appareil BLE
inline constexpr uint8_t kAlertFlagRadarLost     = 1U << 2U; // LD2420 : signal perdu (kRadarSignalTimeoutMs)
inline constexpr uint8_t kAlertFlagPiezoShock    = 1U << 3U; // Écoute structurelle : choc au-dessus du seuil
inline constexpr uint8_t kAlertFlagMask          = 0x0FU;

enum class AlertFrameType : uint8_t {
    Alert     = 1,
    Heartbeat = 2,
};

enum class AlertClass : uint8_t {
    None            = 0,
    Presence        = 1, // Présence humaine (radar dynamique)
    VitalSign       = 2, // Battement de vie / respiration (radar statique)
    StructuralKnock = 3, // Frappe ou choc via Écoute structurelle
    Unknown         = 4,
};
inline constexpr uint8_t kAlertClassMax = static_cast<uint8_t>(AlertClass::Unknown);

enum class AlertState : uint8_t {
    Idle      = 0,
    Suspect   = 1,
    Confirmed = 2,
};
inline constexpr uint8_t kAlertStateMax = static_cast<uint8_t>(AlertState::Confirmed);

inline constexpr uint8_t kRadarStateMax = 3U; // RadarTargetState::PresentSimple

enum class AlertFrameStatus : uint8_t {
    Ok = 0,
    NullBuffer,
    BadLength,
    BadCrc,
    BadVersion,
    BadType,
    BadField,
};

// Représentation mémoire : alignement naturel, 24 octets sans padding.
struct AlertFrameV2 {
    uint8_t  version        = kAlertFrameVersion;
    uint8_t  type           = static_cast<uint8_t>(AlertFrameType::Heartbeat);
    uint16_t seq            = 0U;
    uint32_t uptime_ms      = 0U;
    uint16_t dist_cm        = kAlertDistUnknown;
    uint16_t piezo_shock    = 0U;
    uint8_t  tinyml_class   = static_cast<uint8_t>(AlertClass::None);
    uint8_t  tinyml_state   = static_cast<uint8_t>(AlertState::Idle);
    uint8_t  confidence_pct = 0U;
    uint8_t  flags          = 0U;
    uint8_t  radar_state    = 0U;
    uint8_t  ble_count      = 0U;
    uint8_t  node_id        = 0U;
    std::array<uint8_t, 3U> reserved{};
    uint16_t crc            = 0U;
};

static_assert(sizeof(AlertFrameV2) == 24U, "AlertFrameV2 must be exactly 24 bytes");
static_assert(sizeof(AlertFrameV2) == kAlertFrameSize, "kAlertFrameSize must match AlertFrameV2");
static_assert(sizeof(AlertFrameV2) <= bs::hw::kLoraMaxPayloadBytes,
              "AlertFrameV2 must fit in the LoRa payload");

/// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, sans réflexion, xorout 0).
uint16_t crc16CcittFalse(const uint8_t* data, size_t len) noexcept;

/// Vérifie la cohérence des champs (version, type, énumérations, flags, confiance).
AlertFrameStatus validateAlertFrame(const AlertFrameV2& frame) noexcept;

/// Sérialise `frame` dans `out` (>= kAlertFrameSize octets). Le CRC est recalculé,
/// le champ `frame.crc` est ignoré et les octets réservés sont émis à 0.
AlertFrameStatus encodeAlertFrame(const AlertFrameV2& frame, uint8_t* out,
                                  size_t out_capacity) noexcept;

/// Vrai si `len == kAlertFrameSize` et le CRC stocké correspond aux octets 0..21.
bool verifyAlertFrameCrc(const uint8_t* data, size_t len) noexcept;

/// Désérialise une trame reçue. `out` n'est modifié qu'en cas de succès.
/// Ordre des contrôles : buffer, taille, CRC, version, type, champs.
AlertFrameStatus decodeAlertFrame(const uint8_t* data, size_t len, AlertFrameV2& out) noexcept;

} // namespace bs::core

#endif // BLINDSTORM_CORE_ALERT_FRAME_H
