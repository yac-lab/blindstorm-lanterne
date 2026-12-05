#include "core/alert_frame.h"

namespace bs::core {

namespace {

constexpr uint16_t kCrcPoly = 0x1021U;
constexpr uint16_t kCrcInit = 0xFFFFU;

void writeLe16(uint8_t* dst, uint16_t value) noexcept {
    dst[0] = static_cast<uint8_t>(value & 0xFFU);
    dst[1] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
}

void writeLe32(uint8_t* dst, uint32_t value) noexcept {
    dst[0] = static_cast<uint8_t>(value & 0xFFU);
    dst[1] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    dst[2] = static_cast<uint8_t>((value >> 16U) & 0xFFU);
    dst[3] = static_cast<uint8_t>((value >> 24U) & 0xFFU);
}

uint16_t readLe16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(src[0]) |
                                 static_cast<uint16_t>(static_cast<uint16_t>(src[1]) << 8U));
}

uint32_t readLe32(const uint8_t* src) noexcept {
    return static_cast<uint32_t>(src[0]) | (static_cast<uint32_t>(src[1]) << 8U) |
           (static_cast<uint32_t>(src[2]) << 16U) | (static_cast<uint32_t>(src[3]) << 24U);
}

bool isValidType(uint8_t type) noexcept {
    return (type == static_cast<uint8_t>(AlertFrameType::Alert)) ||
           (type == static_cast<uint8_t>(AlertFrameType::Heartbeat));
}

} // namespace

uint16_t crc16CcittFalse(const uint8_t* data, size_t len) noexcept {
    uint16_t crc = kCrcInit;
    if (data == nullptr) {
        return crc;
    }
    for (size_t i = 0U; i < len; ++i) {
        crc = static_cast<uint16_t>(crc ^ static_cast<uint16_t>(static_cast<uint16_t>(data[i]) << 8U));
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            if ((crc & 0x8000U) != 0U) {
                crc = static_cast<uint16_t>(static_cast<uint16_t>(crc << 1U) ^ kCrcPoly);
            } else {
                crc = static_cast<uint16_t>(crc << 1U);
            }
        }
    }
    return crc;
}

AlertFrameStatus validateAlertFrame(const AlertFrameV2& frame) noexcept {
    if (frame.version != kAlertFrameVersion) {
        return AlertFrameStatus::BadVersion;
    }
    if (!isValidType(frame.type)) {
        return AlertFrameStatus::BadType;
    }
    if ((frame.tinyml_class > kAlertClassMax) || (frame.tinyml_state > kAlertStateMax) ||
        (frame.confidence_pct > kAlertConfidenceMax) || ((frame.flags & ~kAlertFlagMask) != 0U) ||
        (frame.radar_state > kRadarStateMax)) {
        return AlertFrameStatus::BadField;
    }
    return AlertFrameStatus::Ok;
}

AlertFrameStatus encodeAlertFrame(const AlertFrameV2& frame, uint8_t* out,
                                  size_t out_capacity) noexcept {
    if (out == nullptr) {
        return AlertFrameStatus::NullBuffer;
    }
    if (out_capacity < kAlertFrameSize) {
        return AlertFrameStatus::BadLength;
    }
    const AlertFrameStatus status = validateAlertFrame(frame);
    if (status != AlertFrameStatus::Ok) {
        return status;
    }

    out[0] = frame.version;
    out[1] = frame.type;
    writeLe16(&out[2], frame.seq);
    writeLe32(&out[4], frame.uptime_ms);
    writeLe16(&out[8], frame.dist_cm);
    writeLe16(&out[10], frame.piezo_shock);
    out[12] = frame.tinyml_class;
    out[13] = frame.tinyml_state;
    out[14] = frame.confidence_pct;
    out[15] = frame.flags;
    out[16] = frame.radar_state;
    out[17] = frame.ble_count;
    out[18] = frame.node_id;
    out[19] = 0U;
    out[20] = 0U;
    out[21] = 0U;
    writeLe16(&out[kAlertFrameCrcOffset], crc16CcittFalse(out, kAlertFrameCrcOffset));
    return AlertFrameStatus::Ok;
}

bool verifyAlertFrameCrc(const uint8_t* data, size_t len) noexcept {
    if ((data == nullptr) || (len != kAlertFrameSize)) {
        return false;
    }
    return crc16CcittFalse(data, kAlertFrameCrcOffset) == readLe16(&data[kAlertFrameCrcOffset]);
}

AlertFrameStatus decodeAlertFrame(const uint8_t* data, size_t len, AlertFrameV2& out) noexcept {
    if (data == nullptr) {
        return AlertFrameStatus::NullBuffer;
    }
    if (len != kAlertFrameSize) {
        return AlertFrameStatus::BadLength;
    }
    if (!verifyAlertFrameCrc(data, len)) {
        return AlertFrameStatus::BadCrc;
    }

    AlertFrameV2 frame{};
    frame.version = data[0];
    frame.type = data[1];
    frame.seq = readLe16(&data[2]);
    frame.uptime_ms = readLe32(&data[4]);
    frame.dist_cm = readLe16(&data[8]);
    frame.piezo_shock = readLe16(&data[10]);
    frame.tinyml_class = data[12];
    frame.tinyml_state = data[13];
    frame.confidence_pct = data[14];
    frame.flags = data[15];
    frame.radar_state = data[16];
    frame.ble_count = data[17];
    frame.node_id = data[18];
    frame.reserved = {data[19], data[20], data[21]};
    frame.crc = readLe16(&data[kAlertFrameCrcOffset]);

    const AlertFrameStatus status = validateAlertFrame(frame);
    if (status != AlertFrameStatus::Ok) {
        return status;
    }
    out = frame;
    return AlertFrameStatus::Ok;
}

} // namespace bs::core
