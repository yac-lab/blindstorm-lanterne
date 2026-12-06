#ifndef BLINDSTORM_CORE_TACTICAL_MSG_H
#define BLINDSTORM_CORE_TACTICAL_MSG_H

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "config.h"

namespace bs::core {

// ============================================================================
// Messagerie tactique — téléphone (USB-OTG) -> Sonde -> LoRa -> Passerelle -> Station
//
// Trame dédiée, indépendante de la Trame d'alerte AlertFrameV2 (24 octets, inchangée).
// Sur l'air, nous n'émettons que les `text_len` octets utiles du texte (longueur
// variable 8..55 octets) pour réduire le temps d'émission en SF10.
//
// TacticalMsgFrame (LoRa, Sonde -> Passerelle)
//  Off   | Taille | Champ    | Description
// -------+--------+----------+------------------------------------------------
//   0    |   2    | magic    | 0xFE 0x4D ; 0xFE n'apparaît jamais en UTF-8 et
//        |        |          | diffère de la version (2) d'AlertFrameV2
//   2    |   1    | node_id  | Identifiant de la Sonde (même format qu'AlertFrameV2)
//   3    |   1    | msg_seq  | Compteur de messages (wrap 0xFF -> 0), répété à l'identique
//   4    |   1    | text_len | 1..48 octets
//   5    |   N    | text     | UTF-8 valide, sans caractère de contrôle (N = text_len)
//   5+N  |   2    | crc      | CRC-16/CCITT-FALSE (LE) sur les octets 0..4+N
//
// TacticalRelay (USB, Passerelle -> Station uniquement)
//   0    |   2    | magic    | 0xFE 0x52
//   2    |   2    | rssi_dbm | int16 LE, RSSI du paquet reçu
//   4    |   1    | snr_qdb  | int8, SNR en pas de 0,25 dB
//   5    |   M    | frame    | TacticalMsgFrame recopiée telle quelle (8..55 octets)
//
// Ambiguïté connue : un texte de 17 octets donne une trame de 24 octets dont le CRC
// couvre aussi les octets 0..21. Nous testons donc toujours le magic AVANT le CRC
// d'AlertFrameV2 (classifyLoraPayload).
// ============================================================================

inline constexpr uint8_t kTacticalMagic0       = 0xFEU;
inline constexpr uint8_t kTacticalMsgMagic1    = 0x4DU; // 'M'
inline constexpr uint8_t kTacticalRelayMagic1  = 0x52U; // 'R'
inline constexpr size_t  kTacticalTextMax      = 48U;
inline constexpr size_t  kTacticalMsgHeaderSize = 5U;
inline constexpr size_t  kTacticalMsgCrcSize   = 2U;
inline constexpr size_t  kTacticalMsgMinSize   = kTacticalMsgHeaderSize + 1U + kTacticalMsgCrcSize;
inline constexpr size_t  kTacticalMsgMaxSize   =
    kTacticalMsgHeaderSize + kTacticalTextMax + kTacticalMsgCrcSize;
inline constexpr size_t  kTacticalRelayHeaderSize = 5U;
inline constexpr size_t  kTacticalRelayMaxSize = kTacticalRelayHeaderSize + kTacticalMsgMaxSize;

/// Représentation mémoire (le champ `text` n'est émis que sur `text_len` octets).
struct TacticalMsgFrame {
    std::array<uint8_t, 2U> magic{kTacticalMagic0, kTacticalMsgMagic1};
    uint8_t node_id  = 0U;
    uint8_t msg_seq  = 0U;
    uint8_t text_len = 0U;
    std::array<uint8_t, kTacticalTextMax> text{};
    uint16_t crc     = 0U;
};

static_assert(sizeof(TacticalMsgFrame) <= 64U, "TacticalMsgFrame must stay <= 64 bytes");
static_assert(kTacticalMsgMinSize == 8U, "1-byte message = 8 bytes on air");
static_assert(kTacticalMsgMaxSize == 55U, "48-byte message = 55 bytes on air");
static_assert(kTacticalMsgMaxSize <= bs::hw::kLoraRadioMaxPayloadBytes,
              "TacticalMsgFrame must fit in the LoRa radio buffer");
static_assert(kTacticalRelayMaxSize <= 64U, "TacticalRelay must fit a 64-byte USB write");

enum class TacticalMsgStatus : uint8_t {
    Ok = 0,
    NullBuffer,
    BadLength,
    BadMagic,
    BadTextLen,
    BadText,
    BadCrc,
};

/// Copie `in` vers `out` en UTF-8 propre : espaces et contrôles de tête ignorés,
/// contrôles remplacés par une espace, octet invalide remplacé par '?', espaces
/// de fin retirés. Nous ne coupons jamais un caractère multi-octets : celui qui ne
/// tient plus dans `out_cap` est abandonné avec la suite. Retourne la longueur écrite.
size_t copyTacticalText(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap) noexcept;

/// Vrai si `text` est de l'UTF-8 valide sans caractère de contrôle (< 0x20, 0x7F).
bool isValidTacticalText(const uint8_t* text, size_t len) noexcept;

/// Sérialise `frame` (magic et CRC recalculés). `out_len` = 5 + text_len + 2.
TacticalMsgStatus encodeTacticalMsg(const TacticalMsgFrame& frame, uint8_t* out,
                                    size_t out_capacity, size_t& out_len) noexcept;

/// Désérialise une trame reçue. `out` n'est modifié qu'en cas de succès.
/// Ordre des contrôles : buffer, taille minimale, magic, text_len/taille, CRC, texte.
TacticalMsgStatus decodeTacticalMsg(const uint8_t* data, size_t len,
                                    TacticalMsgFrame& out) noexcept;

/// Enveloppe USB de la Passerelle. Retourne la taille écrite (0 si `frame` n'est
/// pas une TacticalMsgFrame valide ou si `out` est trop petit).
size_t encodeTacticalRelay(const uint8_t* frame, size_t frame_len, int16_t rssi_dbm,
                           int8_t snr_qdb, uint8_t* out, size_t out_capacity) noexcept;

enum class LoraPayloadKind : uint8_t {
    Invalid = 0,
    AlertFrame,   // 24 octets, CRC valide (comportement historique de la Passerelle)
    TacticalMsg,  // magic 0xFE 0x4D et trame entièrement valide
};

/// Aiguillage de la Passerelle : magic tactique d'abord, puis CRC d'AlertFrameV2.
LoraPayloadKind classifyLoraPayload(const uint8_t* data, size_t len) noexcept;

// ----------------------------------------------------------------------------
// Sonde : commandes texte reçues sur l'USB (« MSG:<texte>\n »)
// ----------------------------------------------------------------------------

class TacticalCommandParser {
public:
    static constexpr size_t kLineMax = 128U;

    explicit TacticalCommandParser(uint32_t idle_reset_ms = bs::hw::kTacticalLineIdleMs) noexcept
        : idle_reset_ms_(idle_reset_ms) {}

    /// Consomme un octet. Vrai quand une ligne « MSG:<texte> » au texte non vide vient
    /// de se terminer : text()/textLen() restent valides jusqu'au prochain appel.
    /// Une ligne restée incomplète plus de `idle_reset_ms` est abandonnée.
    bool feed(uint8_t byte, uint32_t now_ms) noexcept;

    const uint8_t* text() const noexcept { return text_.data(); }
    uint8_t textLen() const noexcept { return text_len_; }
    /// Lignes terminées mais ignorées (préfixe inconnu ou texte vide).
    uint32_t ignoredLines() const noexcept { return ignored_; }

private:
    bool finishLine() noexcept;

    std::array<uint8_t, kLineMax> line_{};
    std::array<uint8_t, kTacticalTextMax> text_{};
    uint32_t idle_reset_ms_;
    uint32_t last_byte_ms_ = 0U;
    uint32_t ignored_ = 0U;
    size_t len_ = 0U;
    uint8_t text_len_ = 0U;
};

// ----------------------------------------------------------------------------
// Sonde : file d'émission LoRa des messages (2 places, envoi + 1 répétition)
// ----------------------------------------------------------------------------

class TacticalTxQueue {
public:
    static constexpr size_t kCapacity = 2U;
    static constexpr uint8_t kTransmissions = 2U; // envoi initial + 1 répétition

    explicit TacticalTxQueue(uint32_t repeat_ms = bs::hw::kTacticalRepeatMs,
                             uint32_t ttl_ms = bs::hw::kTacticalTtlMs) noexcept
        : repeat_ms_(repeat_ms), ttl_ms_(ttl_ms) {}

    /// Ajoute une trame encodée. File pleine : la plus ancienne trame déjà émise une
    /// fois (seule sa répétition manquerait) cède sa place, sinon le message est refusé.
    bool push(const uint8_t* frame, size_t len, uint32_t now_ms) noexcept;

    /// Trame à émettre maintenant (la plus ancienne échue) ou nullptr. Purge d'abord
    /// les trames plus vieilles que `ttl_ms`.
    const uint8_t* due(uint32_t now_ms, size_t& len) noexcept;

    /// À appeler quand l'émission de la trame rendue par due() a démarré.
    void markSent(uint32_t now_ms) noexcept;

    size_t size() const noexcept;
    bool empty() const noexcept { return size() == 0U; }
    uint32_t dropped() const noexcept { return dropped_; }
    uint32_t expired() const noexcept { return expired_; }

private:
    struct Slot {
        std::array<uint8_t, kTacticalMsgMaxSize> bytes{};
        uint32_t ticket = 0U;
        uint32_t queued_ms = 0U;
        uint32_t next_ms = 0U;
        uint8_t len = 0U;
        uint8_t sent = 0U;
        bool used = false;
    };

    std::array<Slot, kCapacity> slots_{};
    uint32_t repeat_ms_;
    uint32_t ttl_ms_;
    uint32_t next_ticket_ = 0U;
    uint32_t dropped_ = 0U;
    uint32_t expired_ = 0U;
    int8_t last_due_ = -1;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_TACTICAL_MSG_H
