#include "core/ld2420_parser.h"

#include "config.h"

namespace bs::core {

namespace {

constexpr std::array<uint8_t, 4U> kDataHeader = {0xF4U, 0xF3U, 0xF2U, 0xF1U};
constexpr std::array<uint8_t, 4U> kDataTail   = {0xF8U, 0xF7U, 0xF6U, 0xF5U};
constexpr std::array<uint8_t, 4U> kAckHeader  = {0xFDU, 0xFCU, 0xFBU, 0xFAU};
constexpr std::array<uint8_t, 4U> kAckTail    = {0x04U, 0x03U, 0x02U, 0x01U};

constexpr uint32_t kDataHeaderMagic        = 0xF4F3F2F1UL;
constexpr uint32_t kAckHeaderMagic         = 0xFDFCFBFAUL;
constexpr uint16_t kGateEnergyPayloadBytes = 35U;

constexpr bool isAsciiSpace(char c) noexcept {
    return (c == ' ') || (c == '\t');
}

constexpr bool isPrintableAscii(uint8_t byte) noexcept {
    return ((byte >= 0x20U) && (byte <= 0x7EU)) || (byte == static_cast<uint8_t>('\t'));
}

constexpr uint16_t readLe16(uint8_t lo, uint8_t hi) noexcept {
    return static_cast<uint16_t>(lo) | (static_cast<uint16_t>(hi) << 8U);
}

} // namespace

Ld2420Parser::Ld2420Parser(uint32_t init_ms) noexcept {
    reset(init_ms);
}

void Ld2420Parser::reset(uint32_t now_ms) noexcept {
    latest_ = RadarReading{};
    stats_ = RadarParserStats{};
    last_ack_ = Ld2420Ack{};
    ascii_buf_.fill('\0');
    bin_buf_.fill(0U);
    origin_ms_ = now_ms;
    window_ = 0U;
    bin_payload_len_ = 0U;
    window_len_ = 0U;
    bin_pos_ = 0U;
    bin_len_lo_ = 0U;
    prefix_pos_ = 0U;
    ascii_len_ = 0U;
#if BS_DIAG_TEXT
    latest_frame_bytes_ = 0U;
#endif
    state_ = State::Idle;
    bin_kind_ = BinKind::Data;
    has_reading_ = false;
    saw_cr_ = false;
    in_error_episode_ = false;
}

bool Ld2420Parser::matchMagic(uint32_t word, BinKind& out_kind) noexcept {
    if (word == kDataHeaderMagic) {
        out_kind = BinKind::Data;
        return true;
    }
    if (word == kAckHeaderMagic) {
        out_kind = BinKind::Ack;
        return true;
    }
    return false;
}

void Ld2420Parser::pushWindow(uint8_t byte) noexcept {
    window_ = (window_ << 8U) | static_cast<uint32_t>(byte);
    if (window_len_ < 4U) {
        ++window_len_;
    }
}

void Ld2420Parser::clearWindow() noexcept {
    window_ = 0U;
    window_len_ = 0U;
}

bool Ld2420Parser::matchWindowHeader(BinKind& out_kind) const noexcept {
    if (window_len_ < 4U) {
        return false;
    }
    return matchMagic(window_, out_kind);
}

void Ld2420Parser::handleDiscardByte(uint8_t byte, bool count_resync_on_header) noexcept {
    pushWindow(byte);
    BinKind matched_kind = BinKind::Data;
    if (matchWindowHeader(matched_kind)) {
        if (count_resync_on_header && !in_error_episode_) {
            ++stats_.resync_count;
            in_error_episode_ = true;
        }
        bin_kind_ = matched_kind;
        clearWindow();
        state_ = State::BinLenLo;
        return;
    }
    if (byte == static_cast<uint8_t>('\n')) {
        clearWindow();
        in_error_episode_ = false;
        state_ = State::Idle;
    }
}

bool Ld2420Parser::feedByte(uint8_t byte, uint32_t now_ms) noexcept {
    return stepByte(byte, now_ms) > 0U;
}

size_t Ld2420Parser::feedBuffer(const uint8_t* data, size_t len, uint32_t now_ms) noexcept {
    if (data == nullptr || len == 0U) {
        return 0U;
    }
    size_t valid_count = 0U;
    for (size_t i = 0U; i < len; ++i) {
        valid_count += stepByte(data[i], now_ms);
    }
    return valid_count;
}

size_t Ld2420Parser::stepByte(uint8_t initial_byte, uint32_t now_ms) noexcept {
    std::array<uint8_t, kMaxBinaryFrameBodyBytes> queue{};
    queue[0] = initial_byte;
    size_t q_head = 0U;
    size_t q_len = 1U;
    size_t decoded = 0U;

    while (q_head < q_len) {
        const uint8_t byte = queue[q_head++];
        BinKind matched_kind = BinKind::Data;

        switch (state_) {
            case State::Idle: {
                pushWindow(byte);
                if (matchWindowHeader(matched_kind)) {
                    bin_kind_ = matched_kind;
                    clearWindow();
                    state_ = State::BinLenLo;
                    break;
                }
                if (byte == static_cast<uint8_t>('\r')) {
                    ascii_len_ = 0U;
                    saw_cr_ = true;
                    state_ = State::AsciiLine;
                    break;
                }
                if (byte == static_cast<uint8_t>('\n')) {
                    if (in_error_episode_) {
                        in_error_episode_ = false;
                        clearWindow();
                    }
                    break;
                }
                if (byte == kDataHeader[0]) {
                    bin_kind_ = BinKind::Data;
                    prefix_pos_ = 1U;
                    state_ = State::BinHeaderPrefix;
                    break;
                }
                if (byte == kAckHeader[0]) {
                    bin_kind_ = BinKind::Ack;
                    prefix_pos_ = 1U;
                    state_ = State::BinHeaderPrefix;
                    break;
                }
                if (isPrintableAscii(byte)) {
                    ascii_buf_[0] = static_cast<char>(byte);
                    ascii_len_ = 1U;
                    saw_cr_ = false;
                    state_ = State::AsciiLine;
                    break;
                }
                if (!in_error_episode_) {
                    ++stats_.invalid_frames;
                    ++stats_.resync_count;
                    in_error_episode_ = true;
                }
                state_ = State::Desync;
                break;
            }

            case State::BinHeaderPrefix: {
                pushWindow(byte);
                const auto& expected_hdr = (bin_kind_ == BinKind::Data) ? kDataHeader : kAckHeader;
                if (byte == expected_hdr[prefix_pos_]) {
                    ++prefix_pos_;
                    if (prefix_pos_ == 4U) {
                        clearWindow();
                        state_ = State::BinLenLo;
                    }
                    break;
                }
                if (!in_error_episode_) {
                    ++stats_.invalid_frames;
                    ++stats_.resync_count;
                    in_error_episode_ = true;
                }
                if (byte == static_cast<uint8_t>('\n')) {
                    clearWindow();
                    in_error_episode_ = false;
                    state_ = State::Idle;
                } else {
                    state_ = State::Desync;
                }
                break;
            }

            case State::Desync: {
                handleDiscardByte(byte, false);
                break;
            }

            case State::AsciiLine: {
                pushWindow(byte);
                if (byte == static_cast<uint8_t>('\n')) {
#if BS_DIAG_TEXT
                    const uint8_t frame_bytes = ascii_len_ + (saw_cr_ ? 2U : 1U);
#endif
                    clearWindow();
                    state_ = State::Idle;
                    saw_cr_ = false;
                    in_error_episode_ = false;
                    if (ascii_len_ == 0U) {
                        break;
                    }
                    if (parseAsciiLine(now_ms)) {
#if BS_DIAG_TEXT
                        latest_frame_bytes_ = frame_bytes;
#endif
                        ++decoded;
                    } else {
                        ++stats_.invalid_frames;
                    }
                    break;
                }
                if (!saw_cr_ && byte == static_cast<uint8_t>('\r')) {
                    saw_cr_ = true;
                    break;
                }
                if (!saw_cr_ && isPrintableAscii(byte) && ascii_len_ < kMaxAsciiLineBytes) {
                    ascii_buf_[ascii_len_++] = static_cast<char>(byte);
                    if (ascii_len_ >= 2U) {
                        in_error_episode_ = false;
                    }
                    break;
                }
                ascii_len_ = 0U;
                saw_cr_ = false;
                if (!in_error_episode_) {
                    ++stats_.invalid_frames;
                }
                state_ = State::AsciiOverflow;
                break;
            }

            case State::AsciiOverflow: {
                handleDiscardByte(byte, true);
                break;
            }

            case State::BinLenLo: {
                bin_len_lo_ = byte;
                state_ = State::BinLenHi;
                break;
            }

            case State::BinLenHi: {
                const uint16_t payload_len = readLe16(bin_len_lo_, byte);
                const bool valid_len =
                    (bin_kind_ == BinKind::Data)
                        ? ((payload_len >= 3U) && (payload_len <= kMaxBinaryPayloadBytes))
                        : (payload_len <= kMaxBinaryPayloadBytes);
                if (!valid_len) {
                    ++stats_.invalid_frames;
                    ++stats_.resync_count;
                    in_error_episode_ = true;
                    clearWindow();
                    pushWindow(bin_len_lo_);
                    pushWindow(byte);
                    state_ = State::Idle;
                    break;
                }
                bin_payload_len_ = payload_len;
                bin_pos_ = 0U;
                state_ = State::BinPayloadAndTail;
                break;
            }

            case State::BinPayloadAndTail: {
                bin_buf_[bin_pos_++] = byte;
                const size_t expected_total =
                    static_cast<size_t>(bin_payload_len_) + kBinaryTailBytes;
                if (bin_pos_ < expected_total) {
                    break;
                }

                const auto& expected_tail = (bin_kind_ == BinKind::Data) ? kDataTail : kAckTail;
                const bool tail_ok =
                    (bin_buf_[bin_payload_len_ + 0U] == expected_tail[0]) &&
                    (bin_buf_[bin_payload_len_ + 1U] == expected_tail[1]) &&
                    (bin_buf_[bin_payload_len_ + 2U] == expected_tail[2]) &&
                    (bin_buf_[bin_payload_len_ + 3U] == expected_tail[3]);

                if (tail_ok) {
                    clearWindow();
                    state_ = State::Idle;
                    in_error_episode_ = false;
                    if (bin_kind_ == BinKind::Data && parseBinaryDataPayload(now_ms)) {
#if BS_DIAG_TEXT
                        latest_frame_bytes_ = static_cast<uint8_t>(kDataHeader.size() + 2U + expected_total);
#endif
                        ++decoded;
                    } else if (bin_kind_ == BinKind::Ack) {
                        recordAck();
                    }
                    break;
                }

                // Tail failed: penalize once and scan buffered bytes for an embedded header
                ++stats_.invalid_frames;
                ++stats_.resync_count;
                in_error_episode_ = true;

                uint32_t scan_win = 0U;
                size_t found_end = expected_total;
                BinKind found_kind = BinKind::Data;
                for (size_t i = 0U; i < expected_total; ++i) {
                    scan_win = (scan_win << 8U) | static_cast<uint32_t>(bin_buf_[i]);
                    if ((i >= 3U) && matchMagic(scan_win, found_kind)) {
                        found_end = i;
                        break;
                    }
                }

                if (found_end < expected_total) {
                    const size_t replay_count = expected_total - (found_end + 1U);
                    const size_t rem_queue = q_len - q_head;
                    std::array<uint8_t, kMaxBinaryFrameBodyBytes> next_queue{};
                    for (size_t j = 0U; j < replay_count; ++j) {
                        next_queue[j] = bin_buf_[found_end + 1U + j];
                    }
                    for (size_t j = 0U; j < rem_queue; ++j) {
                        next_queue[replay_count + j] = queue[q_head + j];
                    }
                    queue = next_queue;
                    q_head = 0U;
                    q_len = replay_count + rem_queue;
                    bin_kind_ = found_kind;
                    clearWindow();
                    state_ = State::BinLenLo;
                } else {
                    clearWindow();
                    const size_t start = (expected_total > 4U) ? (expected_total - 4U) : 0U;
                    for (size_t i = start; i < expected_total; ++i) {
                        pushWindow(bin_buf_[i]);
                    }
                    state_ = State::Idle;
                }
                break;
            }
        }
    }

    return decoded;
}

bool Ld2420Parser::hasReading() const noexcept {
    return has_reading_;
}

const RadarReading& Ld2420Parser::latest() const noexcept {
    return latest_;
}

bool Ld2420Parser::isSignalLost(uint32_t now_ms, uint32_t timeout_ms) const noexcept {
    const uint32_t ref_ms = has_reading_ ? latest_.timestamp_ms : origin_ms_;
    return (now_ms - ref_ms) > timeout_ms;
}

const RadarParserStats& Ld2420Parser::stats() const noexcept {
    return stats_;
}

void Ld2420Parser::recordAck() noexcept {
    if (bin_payload_len_ < 4U) {
        return; // ACK sans mot de commande ni statut : ignoré
    }
    last_ack_.command = readLe16(bin_buf_[0], bin_buf_[1]);
    last_ack_.status = readLe16(bin_buf_[2], bin_buf_[3]);
    ++stats_.ack_frames;
}

void Ld2420Parser::commitSimpleReading(RadarTargetState state, uint16_t distance_cm,
                                       bool has_distance, bool presence_update,
                                       uint32_t now_ms) noexcept {
    latest_.timestamp_ms = now_ms;
    latest_.distance_cm = distance_cm;
    latest_.state = state;
    latest_.has_distance = has_distance;
    latest_.presence_update = presence_update;
    latest_.has_gate_energies = false;
    latest_.gate_energies.fill(0U);
    has_reading_ = true;
    ++stats_.valid_frames;
}

bool Ld2420Parser::parseBinaryDataPayload(uint32_t now_ms) noexcept {
    RadarTargetState decoded_state = RadarTargetState::None;
    switch (bin_buf_[0]) {
        case 0x00U:
            decoded_state = RadarTargetState::None;
            break;
        case 0x01U:
            decoded_state = RadarTargetState::Moving;
            break;
        case 0x02U:
            decoded_state = RadarTargetState::Static;
            break;
        default:
            ++stats_.invalid_frames;
            return false;
    }

    const uint16_t raw_distance = readLe16(bin_buf_[1], bin_buf_[2]);
    if (raw_distance > bs::hw::kRadarMaxRangeCm) {
        ++stats_.invalid_frames;
        return false;
    }

    latest_.timestamp_ms = now_ms;
    latest_.state = decoded_state;
    latest_.distance_cm = (decoded_state == RadarTargetState::None) ? 0U : raw_distance;
    latest_.has_distance = (decoded_state != RadarTargetState::None);
    latest_.presence_update = true;

    if (bin_payload_len_ == kGateEnergyPayloadBytes) {
        latest_.has_gate_energies = true;
        ++stats_.energy_frames;
        for (size_t i = 0U; i < kLd2420GateCount; ++i) {
            const size_t off = 3U + (i * 2U);
            latest_.gate_energies[i] = readLe16(bin_buf_[off], bin_buf_[off + 1U]);
        }
    } else {
        latest_.has_gate_energies = false;
        latest_.gate_energies.fill(0U);
    }

    has_reading_ = true;
    ++stats_.valid_frames;
    return true;
}

bool Ld2420Parser::parseAsciiLine(uint32_t now_ms) noexcept {
    size_t len = ascii_len_;
    ascii_len_ = 0U;

    while (len > 0U && isAsciiSpace(ascii_buf_[len - 1U])) {
        --len;
    }

    if (len == 3U && ascii_buf_[0] == 'O' && ascii_buf_[1] == 'F' && ascii_buf_[2] == 'F') {
        commitSimpleReading(RadarTargetState::None, 0U, false, true, now_ms);
        return true;
    }

    if (len == 2U && ascii_buf_[0] == 'O' && ascii_buf_[1] == 'N') {
        const bool keep = has_reading_ && latest_.state == RadarTargetState::PresentSimple &&
                          latest_.has_distance;
        commitSimpleReading(RadarTargetState::PresentSimple, keep ? latest_.distance_cm : 0U,
                            keep, true, now_ms);
        return true;
    }

    if (len >= 6U && ascii_buf_[0] == 'R' && ascii_buf_[1] == 'a' && ascii_buf_[2] == 'n' &&
        ascii_buf_[3] == 'g' && ascii_buf_[4] == 'e' && ascii_buf_[5] == ' ') {
        size_t pos = 6U;
        if (pos >= len || ascii_buf_[pos] < '0' || ascii_buf_[pos] > '9') {
            return false;
        }
        uint32_t value = 0U;
        while (pos < len && ascii_buf_[pos] >= '0' && ascii_buf_[pos] <= '9') {
            value = value * 10U + static_cast<uint32_t>(ascii_buf_[pos] - '0');
            if (value > bs::hw::kRadarMaxRangeCm) {
                return false;
            }
            ++pos;
        }
        while (pos < len && isAsciiSpace(ascii_buf_[pos])) {
            ++pos;
        }
        if (pos == len ||
            ((len - pos) == 2U && ascii_buf_[pos] == 'c' && ascii_buf_[pos + 1U] == 'm')) {
            commitSimpleReading(RadarTargetState::PresentSimple, static_cast<uint16_t>(value),
                                true, false, now_ms);
            return true;
        }
    }

    return false;
}

} // namespace bs::core
