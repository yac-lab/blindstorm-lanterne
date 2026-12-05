#ifndef BLINDSTORM_CORE_LD2420_PARSER_H
#define BLINDSTORM_CORE_LD2420_PARSER_H

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "config.h"

namespace bs::core {

inline constexpr size_t kLd2420GateCount = 16U;

enum class RadarTargetState : uint8_t {
    None = 0,
    Moving = 1,
    Static = 2,
    PresentSimple = 3,
};

struct RadarReading {
    uint32_t timestamp_ms = 0U;
    uint16_t distance_cm = 0U;
    RadarTargetState state = RadarTargetState::None;
    bool has_gate_energies = false;
    // Faux si la distance n'est pas mesurée (absence, « ON » sans « Range » préalable).
    bool has_distance = true;
    // Faux pour une ligne ASCII « Range » : mise à jour de distance seule, sans vote
    // de présence (un cycle radar ASCII = « ON »/« OFF » + éventuel « Range »).
    bool presence_update = true;
    std::array<uint16_t, kLd2420GateCount> gate_energies{};
};

/// Dernier ACK de commande reçu (trame FD FC FB FA ... 04 03 02 01).
struct Ld2420Ack {
    uint16_t command = 0U; // mot de commande renvoyé (commande | 0x0100)
    uint16_t status = 0xFFFFU; // 0 = succès
};

struct RadarParserStats {
    uint32_t valid_frames = 0U;
    uint32_t invalid_frames = 0U;
    uint32_t resync_count = 0U;
    uint32_t ack_frames = 0U;    // ACK de commande valides
    uint32_t energy_frames = 0U; // trames binaires de 45 octets (mode énergie 0x04)
};

class Ld2420Parser {
public:
    explicit Ld2420Parser(uint32_t init_ms = 0U) noexcept;

    void reset(uint32_t now_ms = 0U) noexcept;
    bool feedByte(uint8_t byte, uint32_t now_ms) noexcept;
    size_t feedBuffer(const uint8_t* data, size_t len, uint32_t now_ms) noexcept;

    bool hasReading() const noexcept;
    const RadarReading& latest() const noexcept;
    bool isSignalLost(uint32_t now_ms, uint32_t timeout_ms) const noexcept;
    const RadarParserStats& stats() const noexcept;
    const Ld2420Ack& lastAck() const noexcept { return last_ack_; }
#if BS_DIAG_TEXT
    uint8_t latestFrameBytes() const noexcept { return latest_frame_bytes_; }
#endif

private:
    static constexpr size_t kMaxAsciiLineBytes = 32U;
    static constexpr size_t kMaxBinaryPayloadBytes = 64U;
    static constexpr size_t kBinaryTailBytes = 4U;
    static constexpr size_t kMaxBinaryFrameBodyBytes = kMaxBinaryPayloadBytes + kBinaryTailBytes;

    enum class State : uint8_t {
        Idle = 0,
        AsciiLine,
        AsciiOverflow,
        Desync,
        BinHeaderPrefix,
        BinLenLo,
        BinLenHi,
        BinPayloadAndTail,
    };

    enum class BinKind : uint8_t {
        Data = 0,
        Ack = 1,
    };

    static bool matchMagic(uint32_t word, BinKind& out_kind) noexcept;
    size_t stepByte(uint8_t initial_byte, uint32_t now_ms) noexcept;
    void pushWindow(uint8_t byte) noexcept;
    void clearWindow() noexcept;
    bool matchWindowHeader(BinKind& out_kind) const noexcept;
    void handleDiscardByte(uint8_t byte, bool count_resync_on_header) noexcept;
    bool parseAsciiLine(uint32_t now_ms) noexcept;
    void commitSimpleReading(RadarTargetState state, uint16_t distance_cm, bool has_distance,
                             bool presence_update, uint32_t now_ms) noexcept;
    bool parseBinaryDataPayload(uint32_t now_ms) noexcept;
    void recordAck() noexcept;

    RadarReading latest_{};
    RadarParserStats stats_{};
    Ld2420Ack last_ack_{};
    std::array<char, kMaxAsciiLineBytes> ascii_buf_{};
    std::array<uint8_t, kMaxBinaryFrameBodyBytes> bin_buf_{};
    uint32_t origin_ms_ = 0U;
    uint32_t window_ = 0U;
    uint16_t bin_payload_len_ = 0U;
    uint8_t window_len_ = 0U;
    uint8_t bin_pos_ = 0U;
    uint8_t bin_len_lo_ = 0U;
    uint8_t prefix_pos_ = 0U;
    uint8_t ascii_len_ = 0U;
#if BS_DIAG_TEXT
    uint8_t latest_frame_bytes_ = 0U;
#endif
    State state_ = State::Idle;
    BinKind bin_kind_ = BinKind::Data;
    bool has_reading_ = false;
    bool saw_cr_ = false;
    bool in_error_episode_ = false;
};

} // namespace bs::core

#endif // BLINDSTORM_CORE_LD2420_PARSER_H
