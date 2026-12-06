#include "core/rf_scan_frame.h"

#include <string.h>

#include "core/alert_frame.h"

namespace bs::core {

namespace {

constexpr uint8_t kPrefix[] = {'S', 'C', 'A', 'N', '_', 'R', 'F'};
constexpr size_t kPrefixLen = sizeof(kPrefix);
constexpr uint8_t kSuffixFast[] = {':', 'F', 'A', 'S', 'T'};
constexpr uint8_t kSuffixFull[] = {':', 'F', 'U', 'L', 'L'};
constexpr size_t kSuffixLen = sizeof(kSuffixFast);

static_assert(sizeof(kSuffixFull) == kSuffixLen, "FAST/FULL suffixes share one length");
static_assert(kPrefixLen + kSuffixLen <= RfScanCommandParser::kLineMax,
              "Longest command must fit the line buffer");

void writeLe16(uint8_t* dst, uint16_t value) noexcept {
    dst[0] = static_cast<uint8_t>(value & 0xFFU);
    dst[1] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
}

uint16_t readLe16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(src[0]) |
                                 static_cast<uint16_t>(static_cast<uint16_t>(src[1]) << 8U));
}

} // namespace

RfScanFrameStatus validateRfScanFrame(const RfScanFrame& frame) noexcept {
    if (((frame.flags & static_cast<uint8_t>(~kRfScanFlagMask)) != 0U) ||
        (frame.ble_close_count > frame.ble_count) ||
        (frame.wifi_close_clients > frame.wifi_clients) ||
        (frame.channels_scanned > kRfMaxWifiChannel)) {
        return RfScanFrameStatus::BadField;
    }
    return RfScanFrameStatus::Ok;
}

RfScanFrameStatus encodeRfScanFrame(const RfScanFrame& frame, uint8_t* out,
                                    size_t out_capacity) noexcept {
    if (out == nullptr) {
        return RfScanFrameStatus::NullBuffer;
    }
    if (out_capacity < kRfScanFrameSize) {
        return RfScanFrameStatus::BadLength;
    }
    const RfScanFrameStatus status = validateRfScanFrame(frame);
    if (status != RfScanFrameStatus::Ok) {
        return status;
    }
    out[0] = kRfScanMagic0;
    out[1] = kRfScanResultMagic1;
    out[2] = frame.node_id;
    out[3] = frame.scan_seq;
    out[4] = frame.flags;
    out[5] = frame.duration_s;
    out[6] = frame.ble_count;
    out[7] = frame.ble_close_count;
    out[8] = static_cast<uint8_t>(frame.ble_max_rssi);
    out[9] = frame.wifi_clients;
    out[10] = frame.wifi_close_clients;
    out[11] = static_cast<uint8_t>(frame.wifi_max_rssi);
    out[12] = frame.wifi_aps;
    out[13] = frame.channels_scanned;
    writeLe16(&out[kRfScanFrameCrcOffset], crc16CcittFalse(out, kRfScanFrameCrcOffset));
    return RfScanFrameStatus::Ok;
}

RfScanFrameStatus decodeRfScanFrame(const uint8_t* data, size_t len, RfScanFrame& out) noexcept {
    if (data == nullptr) {
        return RfScanFrameStatus::NullBuffer;
    }
    if (len != kRfScanFrameSize) {
        return RfScanFrameStatus::BadLength;
    }
    if ((data[0] != kRfScanMagic0) || (data[1] != kRfScanResultMagic1)) {
        return RfScanFrameStatus::BadMagic;
    }
    const uint16_t crc = readLe16(&data[kRfScanFrameCrcOffset]);
    if (crc16CcittFalse(data, kRfScanFrameCrcOffset) != crc) {
        return RfScanFrameStatus::BadCrc;
    }
    RfScanFrame frame{};
    frame.node_id = data[2];
    frame.scan_seq = data[3];
    frame.flags = data[4];
    frame.duration_s = data[5];
    frame.ble_count = data[6];
    frame.ble_close_count = data[7];
    frame.ble_max_rssi = static_cast<int8_t>(data[8]);
    frame.wifi_clients = data[9];
    frame.wifi_close_clients = data[10];
    frame.wifi_max_rssi = static_cast<int8_t>(data[11]);
    frame.wifi_aps = data[12];
    frame.channels_scanned = data[13];
    frame.crc = crc;
    const RfScanFrameStatus status = validateRfScanFrame(frame);
    if (status != RfScanFrameStatus::Ok) {
        return status;
    }
    out = frame;
    return RfScanFrameStatus::Ok;
}

RfScanFrameStatus encodeRfScanCmd(const RfScanCmdFrame& cmd, uint8_t* out,
                                  size_t out_capacity) noexcept {
    if (out == nullptr) {
        return RfScanFrameStatus::NullBuffer;
    }
    if (out_capacity < kRfScanCmdFrameSize) {
        return RfScanFrameStatus::BadLength;
    }
    if (cmd.mode > kRfScanModeMax) {
        return RfScanFrameStatus::BadField;
    }
    out[0] = kRfScanMagic0;
    out[1] = kRfScanCmdMagic1;
    out[2] = cmd.target_node_id;
    out[3] = cmd.cmd_seq;
    out[4] = cmd.mode;
    writeLe16(&out[kRfScanCmdCrcOffset], crc16CcittFalse(out, kRfScanCmdCrcOffset));
    return RfScanFrameStatus::Ok;
}

RfScanFrameStatus decodeRfScanCmd(const uint8_t* data, size_t len, RfScanCmdFrame& out) noexcept {
    if (data == nullptr) {
        return RfScanFrameStatus::NullBuffer;
    }
    if (len != kRfScanCmdFrameSize) {
        return RfScanFrameStatus::BadLength;
    }
    if ((data[0] != kRfScanMagic0) || (data[1] != kRfScanCmdMagic1)) {
        return RfScanFrameStatus::BadMagic;
    }
    const uint16_t crc = readLe16(&data[kRfScanCmdCrcOffset]);
    if (crc16CcittFalse(data, kRfScanCmdCrcOffset) != crc) {
        return RfScanFrameStatus::BadCrc;
    }
    if (data[4] > kRfScanModeMax) {
        return RfScanFrameStatus::BadField;
    }
    RfScanCmdFrame cmd{};
    cmd.target_node_id = data[2];
    cmd.cmd_seq = data[3];
    cmd.mode = data[4];
    cmd.crc = crc;
    out = cmd;
    return RfScanFrameStatus::Ok;
}

bool isRfScanFrame(const uint8_t* data, size_t len) noexcept {
    RfScanFrame frame{};
    return decodeRfScanFrame(data, len, frame) == RfScanFrameStatus::Ok;
}

bool isRfScanCmd(const uint8_t* data, size_t len) noexcept {
    RfScanCmdFrame cmd{};
    return decodeRfScanCmd(data, len, cmd) == RfScanFrameStatus::Ok;
}

size_t encodeRfScanRelay(const uint8_t* frame, size_t frame_len, int16_t rssi_dbm,
                         int8_t snr_qdb, uint8_t* out, size_t out_capacity) noexcept {
    if ((out == nullptr) || (out_capacity < kRfScanRelaySize) ||
        !isRfScanFrame(frame, frame_len)) {
        return 0U;
    }
    out[0] = kRfScanMagic0;
    out[1] = kRfScanRelayMagic1;
    writeLe16(&out[2], static_cast<uint16_t>(rssi_dbm));
    out[4] = static_cast<uint8_t>(snr_qdb);
    memcpy(&out[kRfScanRelayHeaderSize], frame, kRfScanFrameSize);
    return kRfScanRelaySize;
}

// ----------------------------------------------------------------------------
// RfScanCommandParser
// ----------------------------------------------------------------------------

bool RfScanCommandParser::feed(uint8_t byte, uint32_t now_ms) noexcept {
    if (((len_ > 0U) || overflow_) && ((now_ms - last_byte_ms_) > idle_reset_ms_)) {
        len_ = 0U; // ligne interrompue (câble débranché, écriture partielle)
        overflow_ = false;
    }
    last_byte_ms_ = now_ms;
    if (byte == static_cast<uint8_t>('\n')) {
        const bool ready = !overflow_ && finishLine();
        len_ = 0U;
        overflow_ = false;
        return ready;
    }
    if ((byte == static_cast<uint8_t>('\r')) || overflow_) {
        return false;
    }
    if (len_ < kLineMax) {
        line_[len_++] = byte;
    } else {
        overflow_ = true; // ligne trop longue : jamais une commande valide
    }
    return false;
}

bool RfScanCommandParser::finishLine() noexcept {
    size_t n = len_;
    while ((n > 0U) && (line_[n - 1U] == static_cast<uint8_t>(' '))) {
        --n;
    }
    if ((n < kPrefixLen) || (memcmp(line_.data(), kPrefix, kPrefixLen) != 0)) {
        return false; // autre commande (« MSG: »…) : pas la nôtre
    }
    if (n == kPrefixLen) {
        mode_ = RfScanMode::Fast;
        return true;
    }
    if (n == (kPrefixLen + kSuffixLen)) {
        if (memcmp(&line_[kPrefixLen], kSuffixFast, kSuffixLen) == 0) {
            mode_ = RfScanMode::Fast;
            return true;
        }
        if (memcmp(&line_[kPrefixLen], kSuffixFull, kSuffixLen) == 0) {
            mode_ = RfScanMode::Full;
            return true;
        }
    }
    ++rejected_;
    return false;
}

} // namespace bs::core
