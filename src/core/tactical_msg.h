#ifndef BLINDSTORM_CORE_TACTICAL_MSG_H
#define BLINDSTORM_CORE_TACTICAL_MSG_H

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"

namespace bs::core {

// ============================================================================
// Messagerie tactique bidirectionnelle
//   montant    : téléphone (USB-OTG) -> Sonde -> LoRa -> Passerelle -> Station  (magic FE 4D)
//   descendant : Station -> Passerelle -> LoRa -> Sonde -> téléphone (USB-OTG)  (magic FE 4E)
//
// Trame dédiée, indépendante de la Trame d'alerte AlertFrameV2 (24 octets, inchangée).
// Sur l'air, nous n'émettons que les `text_len` octets utiles du texte (longueur
// variable 8..55 octets) pour réduire le temps d'émission en SF10.
//
// TacticalMsgFrame (LoRa, même structure dans les deux sens)
//  Off   | Taille | Champ    | Description
// -------+--------+----------+------------------------------------------------
//   0    |   2    | magic    | 0xFE 0x4D (Sonde -> QG) ou 0xFE 0x4E (QG -> Sonde) ;
//        |        |          | 0xFE n'apparaît jamais en UTF-8 et diffère de la
//        |        |          | version (2) d'AlertFrameV2
//   2    |   1    | node_id  | FE 4D : Sonde émettrice ; FE 4E : Sonde cible (0x00 = toutes)
//   3    |   1    | msg_seq  | Compteur de messages (wrap 0xFF -> 0), répété à l'identique
//   4    |   1    | text_len | 1..48 octets
//   5    |   N    | text     | UTF-8 valide, sans caractère de contrôle (N = text_len)
//   5+N  |   2    | crc      | CRC-16/CCITT-FALSE (LE) sur les octets 0..4+N
//
// TacticalRelay (USB, Passerelle -> Station uniquement, FE 4D seulement)
//   0    |   2    | magic    | 0xFE 0x52
//   2    |   2    | rssi_dbm | int16 LE, RSSI du paquet reçu
//   4    |   1    | snr_qdb  | int8, SNR en pas de 0,25 dB
//   5    |   M    | frame    | TacticalMsgFrame recopiée telle quelle (8..55 octets)
//
// Sens descendant : la Station écrit « MSG:<texte>\n » sur l'USB de la Passerelle, qui
// émet une trame FE 4E ; la Sonde recopie cette trame telle quelle sur son USB-OTG.
//
// Ambiguïté connue : un texte de 17 octets donne une trame de 24 octets dont le CRC
// couvre aussi les octets 0..21. Nous testons donc toujours le magic AVANT le CRC
// d'AlertFrameV2 (classifyLoraPayload).
// ============================================================================

inline constexpr uint8_t kTacticalMagic0       = 0xFEU;
inline constexpr uint8_t kTacticalMsgMagic1    = 0x4DU; // 'M' : Sonde -> QG
inline constexpr uint8_t kTacticalDownMagic1   = 0x4EU; // 'N' : QG -> Sonde
inline constexpr uint8_t kTacticalRelayMagic1  = 0x52U; // 'R'
inline constexpr uint8_t kTacticalBroadcastNode = 0x00U; // FE 4E : toutes les Sondes
inline constexpr size_t  kTacticalTextMax      = 48U;
inline constexpr size_t  kTacticalMsgHeaderSize = 5U;
inline constexpr size_t  kTacticalMsgCrcSize   = 2U;
inline constexpr size_t  kTacticalMsgMinSize   = kTacticalMsgHeaderSize + 1U + kTacticalMsgCrcSize;
inline constexpr size_t  kTacticalMsgMaxSize   =
    kTacticalMsgHeaderSize + kTacticalTextMax + kTacticalMsgCrcSize;
inline constexpr size_t  kTacticalRelayHeaderSize = 5U;
inline constexpr size_t  kTacticalRelayMaxSize = kTacticalRelayHeaderSize + kTacticalMsgMaxSize;

/// Sens d'une TacticalMsgFrame, porté par le second octet du magic.
enum class TacticalDirection : uint8_t {
    ProbeToQg = kTacticalMsgMagic1,  // FE 4D
    QgToProbe = kTacticalDownMagic1, // FE 4E
};

/// Représentation mémoire (le champ `text` n'est émis que sur `text_len` octets).
/// `magic` vaut FE 4D par défaut ; FE 4E pour le sens QG -> Sonde.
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

/// Sérialise `frame` (CRC recalculé). Le magic est repris de `frame.magic` : FE 4D
/// ou FE 4E, sinon BadMagic. `out_len` = 5 + text_len + 2.
TacticalMsgStatus encodeTacticalMsg(const TacticalMsgFrame& frame, uint8_t* out,
                                    size_t out_capacity, size_t& out_len) noexcept;

/// Désérialise une trame reçue du sens `direction` (FE 4D par défaut) : un magic de
/// l'autre sens donne BadMagic. `out` n'est modifié qu'en cas de succès.
/// Ordre des contrôles : buffer, taille minimale, magic, text_len/taille, CRC, texte.
TacticalMsgStatus decodeTacticalMsg(const uint8_t* data, size_t len, TacticalMsgFrame& out,
                                    TacticalDirection direction =
                                        TacticalDirection::ProbeToQg) noexcept;

/// Enveloppe USB de la Passerelle. Retourne la taille écrite (0 si `frame` n'est
/// pas une TacticalMsgFrame FE 4D valide ou si `out` est trop petit) : une trame
/// FE 4E n'est jamais relayée vers la Station.
size_t encodeTacticalRelay(const uint8_t* frame, size_t frame_len, int16_t rssi_dbm,
                           int8_t snr_qdb, uint8_t* out, size_t out_capacity) noexcept;

enum class LoraPayloadKind : uint8_t {
    Invalid = 0,
    AlertFrame,   // 24 octets, CRC valide (comportement historique de la Passerelle)
    TacticalMsg,  // magic 0xFE 0x4D et trame entièrement valide (Sonde -> QG)
    TacticalDown, // magic 0xFE 0x4E et trame entièrement valide (QG -> Sonde)
};

/// Aiguillage LoRa : magic tactique d'abord, puis CRC d'AlertFrameV2. Un premier
/// octet 0xFE n'est jamais une Trame d'alerte (sa version vaut 2).
LoraPayloadKind classifyLoraPayload(const uint8_t* data, size_t len) noexcept;

// ----------------------------------------------------------------------------
// Sonde : déduplication des messages du QG (FE 4E émis deux fois, même msg_seq)
// ----------------------------------------------------------------------------

class TacticalDedup {
public:
    static constexpr size_t kSlots = 8U;

    explicit TacticalDedup(uint32_t window_ms = bs::hw::kTacticalDedupMs) noexcept
        : window_ms_(window_ms) {}

    /// Vrai si `msg_seq` n'a pas été vu depuis moins de `window_ms` (il est alors
    /// mémorisé), faux pour une répétition. Table pleine : la plus ancienne entrée cède.
    bool accept(uint8_t msg_seq, uint32_t now_ms) noexcept;

private:
    struct Entry {
        uint32_t ms = 0U;
        uint8_t seq = 0U;
        bool used = false;
    };

    std::array<Entry, kSlots> entries_{};
    uint32_t window_ms_;
};

// ----------------------------------------------------------------------------
// Tour de parole LoRa (canal semi-duplex partagé, sans accusé de réception)
//
// Logique pure : la HAL ne fournit que « réception en cours » (en-tête LoRa valide).
//  - Sonde     : écoute garantie `listen_after_tx_ms` après chaque émission, puis
//                émission reportée tant qu'une trame arrive (borné).
//  - Passerelle: envoi initial d'un message juste après une trame de la Sonde (elle
//                écoute alors), ou sans attendre si la Sonde reste muette.
// ----------------------------------------------------------------------------

class LoraTurnTaking {
public:
    struct Config {
        uint32_t listen_after_tx_ms = 0U; // écoute garantie après chaque fin d'émission
        uint32_t rx_guard_max_ms    = 0U; // report maximal d'une émission par une réception
        uint32_t sync_window_ms     = 0U; // émission « juste après » une trame du pair
        uint32_t sync_max_wait_ms   = 0U; // 0 = pas de synchronisation sur le pair
    };

    explicit LoraTurnTaking(const Config& cfg) noexcept : cfg_(cfg) {}

    /// Fin d'émission (TX_DONE, délai dépassé ou panne).
    void noteTxDone(uint32_t now_ms) noexcept;
    /// Trame valide reçue du pair.
    void notePeerHeard(uint32_t now_ms) noexcept;
    /// Plus rien à émettre : l'attente en cours est oubliée.
    void idle() noexcept;
    /// L'émission vient de démarrer.
    void noteTxStarted() noexcept { idle(); }

    /// Étape 1, sans accès radio : fenêtre d'écoute écoulée et, si `want_sync`,
    /// pair entendu depuis moins de `sync_window_ms` (ou attente maximale dépassée).
    bool timingAllows(uint32_t now_ms, bool want_sync) noexcept;
    /// Étape 2 : aucune réception en cours ; une réception ne retarde l'émission
    /// que de `rx_guard_max_ms` au plus (drapeau radio resté levé).
    bool channelAllows(bool rx_busy, uint32_t now_ms) noexcept;

private:
    Config cfg_;
    uint32_t tx_done_ms_ = 0U;
    uint32_t peer_ms_ = 0U;
    uint32_t wait_start_ms_ = 0U;
    uint32_t rx_start_ms_ = 0U;
    bool has_tx_done_ = false;
    bool has_peer_ = false;
    bool waiting_ = false;
    bool rx_waiting_ = false;
};

// ----------------------------------------------------------------------------
// Sonde : à qui la radio ? Trames d'alerte et messages (FE 4D, bilan FE 4F) se partagent
// un seul émetteur.
//
// Au repos, la Trame passe d'abord : un battement toutes les kLoraHeartbeatMs laisse largement
// la place aux messages. En alerte, la Trame suivante est prête (kLoraAlertCooldownMs) avant
// que la radio ne soit libre (~371 ms d'émission + kLoraListenAfterTxMs) : servir toujours la
// Trame d'abord retenait les messages jusqu'à leur expiration. Quand les deux attendent :
//  - chacun son tour : un message part juste après une Trame, puis une Trame repasse avant
//    le message suivant ; une rafale de messages n'affame donc jamais les Trames ;
//  - une nouvelle alerte ou un coup passe d'abord, kMaxOvertakes Trames de suite au plus :
//    des coups sans fin ne retiennent pas non plus les messages.
// ----------------------------------------------------------------------------

class LoraTxArbiter {
public:
    static constexpr uint8_t kMaxOvertakes = 3U;

    enum class Turn : uint8_t {
        None = 0,
        Alert,   // Trame d'alerte en attente
        Message, // message en attente
    };

    /// `frame` attend la radio. Si elle remplace une Trame jamais partie (`replaces_waiting`),
    /// elle en garde le coup : sinon un coup entendu pendant un message n'arriverait pas au QG.
    /// Nouvelle alerte : état plus élevé, ou autre classe confirmée, que la dernière Trame
    /// partie en LoRa.
    void queueAlert(AlertFrameV2& frame, bool replaces_waiting) noexcept;

    /// Prochaine émission, selon ce qui attend.
    Turn next(bool alert_waiting, bool message_waiting) const noexcept;

    /// L'émission de la Trame, ou du message, vient de démarrer.
    void noteAlertSent(bool message_waiting) noexcept;
    void noteMessageSent() noexcept;

private:
    AlertState queued_state_ = AlertState::Idle;
    AlertState sent_state_ = AlertState::Idle;
    AlertClass queued_class_ = AlertClass::None;
    AlertClass sent_class_ = AlertClass::None;
    uint16_t queued_piezo_ = 0U; // crête piézo de la Trame en attente
    uint8_t overtakes_ = 0U;     // Trames parties de suite devant un message en attente
    bool queued_knock_ = false;
    bool queued_is_news_ = false;
    bool message_sent_last_ = false;
};

// ----------------------------------------------------------------------------
// Sonde (téléphone) et Passerelle (Station) : commandes texte reçues sur l'USB
// (« MSG:<texte>\n »)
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
// Sonde (FE 4D) et Passerelle (FE 4E) : file d'émission LoRa des messages
// (2 places, envoi + 1 répétition)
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

    /// Émissions déjà faites de la trame rendue par le dernier due() (0 = envoi initial).
    uint8_t dueSent() const noexcept {
        return (last_due_ < 0) ? 0U : slots_[static_cast<size_t>(last_due_)].sent;
    }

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
