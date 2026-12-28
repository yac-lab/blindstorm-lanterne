#include "core/tactical_msg.h"

#include <string.h>

#include "core/alert_frame.h"

namespace bs::core {

namespace {

constexpr uint8_t kCommandPrefix[] = {'M', 'S', 'G', ':'};
constexpr size_t kCommandPrefixLen = sizeof(kCommandPrefix);

void writeLe16(uint8_t* dst, uint16_t value) noexcept {
    dst[0] = static_cast<uint8_t>(value & 0xFFU);
    dst[1] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
}

uint16_t readLe16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(src[0]) |
                                 static_cast<uint16_t>(static_cast<uint16_t>(src[1]) << 8U));
}

bool isControl(uint8_t byte) noexcept {
    return (byte < 0x20U) || (byte == 0x7FU);
}

bool isBlank(uint8_t byte) noexcept {
    return (byte <= 0x20U) || (byte == 0x7FU);
}

// Longueur (1..4) de la séquence UTF-8 valide qui commence en `p`, 0 si elle est
// invalide (surlongue, surrogate, > U+10FFFF) ou tronquée par `avail`.
size_t utf8SequenceLength(const uint8_t* p, size_t avail) noexcept {
    const uint8_t lead = p[0];
    if (lead < 0x80U) {
        return 1U;
    }
    size_t n = 0U;
    uint8_t lo = 0x80U;
    uint8_t hi = 0xBFU;
    if ((lead >= 0xC2U) && (lead <= 0xDFU)) {
        n = 2U;
    } else if ((lead >= 0xE0U) && (lead <= 0xEFU)) {
        n = 3U;
        if (lead == 0xE0U) {
            lo = 0xA0U;
        } else if (lead == 0xEDU) {
            hi = 0x9FU;
        }
    } else if ((lead >= 0xF0U) && (lead <= 0xF4U)) {
        n = 4U;
        if (lead == 0xF0U) {
            lo = 0x90U;
        } else if (lead == 0xF4U) {
            hi = 0x8FU;
        }
    } else {
        return 0U;
    }
    if ((avail < n) || (p[1] < lo) || (p[1] > hi)) {
        return 0U;
    }
    for (size_t i = 2U; i < n; ++i) {
        if ((p[i] < 0x80U) || (p[i] > 0xBFU)) {
            return 0U;
        }
    }
    return n;
}

} // namespace

size_t copyTacticalText(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap) noexcept {
    if ((in == nullptr) || (out == nullptr)) {
        return 0U;
    }
    size_t i = 0U;
    while ((i < in_len) && isBlank(in[i])) {
        ++i;
    }
    size_t o = 0U;
    while (i < in_len) {
        const size_t n = utf8SequenceLength(&in[i], in_len - i);
        if (n == 0U) {
            if (o >= out_cap) {
                break;
            }
            out[o++] = static_cast<uint8_t>('?');
            ++i;
            continue;
        }
        if ((o + n) > out_cap) {
            break; // jamais de caractère coupé : il est abandonné avec la suite
        }
        if ((n == 1U) && isControl(in[i])) {
            out[o] = static_cast<uint8_t>(' ');
        } else {
            memcpy(&out[o], &in[i], n);
        }
        o += n;
        i += n;
    }
    while ((o > 0U) && (out[o - 1U] == static_cast<uint8_t>(' '))) {
        --o;
    }
    return o;
}

bool isValidTacticalText(const uint8_t* text, size_t len) noexcept {
    if (text == nullptr) {
        return false;
    }
    size_t i = 0U;
    while (i < len) {
        const size_t n = utf8SequenceLength(&text[i], len - i);
        if ((n == 0U) || ((n == 1U) && isControl(text[i]))) {
            return false;
        }
        i += n;
    }
    return true;
}

TacticalMsgStatus encodeTacticalMsg(const TacticalMsgFrame& frame, uint8_t* out,
                                    size_t out_capacity, size_t& out_len) noexcept {
    if (out == nullptr) {
        return TacticalMsgStatus::NullBuffer;
    }
    if ((frame.magic[0] != kTacticalMagic0) ||
        ((frame.magic[1] != kTacticalMsgMagic1) && (frame.magic[1] != kTacticalDownMagic1))) {
        return TacticalMsgStatus::BadMagic;
    }
    if ((frame.text_len == 0U) || (frame.text_len > kTacticalTextMax)) {
        return TacticalMsgStatus::BadTextLen;
    }
    const size_t crc_offset = kTacticalMsgHeaderSize + frame.text_len;
    const size_t total = crc_offset + kTacticalMsgCrcSize;
    if (out_capacity < total) {
        return TacticalMsgStatus::BadLength;
    }
    if (!isValidTacticalText(frame.text.data(), frame.text_len)) {
        return TacticalMsgStatus::BadText;
    }
    out[0] = kTacticalMagic0;
    out[1] = frame.magic[1];
    out[2] = frame.node_id;
    out[3] = frame.msg_seq;
    out[4] = frame.text_len;
    memcpy(&out[kTacticalMsgHeaderSize], frame.text.data(), frame.text_len);
    writeLe16(&out[crc_offset], crc16CcittFalse(out, crc_offset));
    out_len = total;
    return TacticalMsgStatus::Ok;
}

TacticalMsgStatus decodeTacticalMsg(const uint8_t* data, size_t len, TacticalMsgFrame& out,
                                    TacticalDirection direction) noexcept {
    if (data == nullptr) {
        return TacticalMsgStatus::NullBuffer;
    }
    if ((len < kTacticalMsgMinSize) || (len > kTacticalMsgMaxSize)) {
        return TacticalMsgStatus::BadLength;
    }
    const uint8_t magic1 = static_cast<uint8_t>(direction);
    if ((data[0] != kTacticalMagic0) || (data[1] != magic1)) {
        return TacticalMsgStatus::BadMagic;
    }
    const uint8_t text_len = data[4];
    if ((text_len == 0U) || (text_len > kTacticalTextMax)) {
        return TacticalMsgStatus::BadTextLen;
    }
    const size_t crc_offset = kTacticalMsgHeaderSize + text_len;
    if (len != (crc_offset + kTacticalMsgCrcSize)) {
        return TacticalMsgStatus::BadLength;
    }
    const uint16_t crc = readLe16(&data[crc_offset]);
    if (crc16CcittFalse(data, crc_offset) != crc) {
        return TacticalMsgStatus::BadCrc;
    }
    if (!isValidTacticalText(&data[kTacticalMsgHeaderSize], text_len)) {
        return TacticalMsgStatus::BadText;
    }
    TacticalMsgFrame frame{};
    frame.magic[1] = magic1;
    frame.node_id = data[2];
    frame.msg_seq = data[3];
    frame.text_len = text_len;
    memcpy(frame.text.data(), &data[kTacticalMsgHeaderSize], text_len);
    frame.crc = crc;
    out = frame;
    return TacticalMsgStatus::Ok;
}

size_t encodeTacticalRelay(const uint8_t* frame, size_t frame_len, int16_t rssi_dbm,
                           int8_t snr_qdb, uint8_t* out, size_t out_capacity) noexcept {
    TacticalMsgFrame check{};
    if ((out == nullptr) ||
        (decodeTacticalMsg(frame, frame_len, check) != TacticalMsgStatus::Ok)) {
        return 0U;
    }
    const size_t total = kTacticalRelayHeaderSize + frame_len;
    if (out_capacity < total) {
        return 0U;
    }
    out[0] = kTacticalMagic0;
    out[1] = kTacticalRelayMagic1;
    writeLe16(&out[2], static_cast<uint16_t>(rssi_dbm));
    out[4] = static_cast<uint8_t>(snr_qdb);
    memcpy(&out[kTacticalRelayHeaderSize], frame, frame_len);
    return total;
}

LoraPayloadKind classifyLoraPayload(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr) {
        return LoraPayloadKind::Invalid;
    }
    if ((len >= 1U) && (data[0] == kTacticalMagic0)) {
        // Jamais une Trame d'alerte (version 2) : un texte de 17 octets donnerait
        // pourtant 24 octets au CRC valide, d'où ce test avant verifyAlertFrameCrc().
        TacticalMsgFrame frame{};
        if (decodeTacticalMsg(data, len, frame, TacticalDirection::ProbeToQg) ==
            TacticalMsgStatus::Ok) {
            return LoraPayloadKind::TacticalMsg;
        }
        if (decodeTacticalMsg(data, len, frame, TacticalDirection::QgToProbe) ==
            TacticalMsgStatus::Ok) {
            return LoraPayloadKind::TacticalDown;
        }
        return LoraPayloadKind::Invalid;
    }
    return verifyAlertFrameCrc(data, len) ? LoraPayloadKind::AlertFrame
                                          : LoraPayloadKind::Invalid;
}

// ----------------------------------------------------------------------------
// TacticalDedup
// ----------------------------------------------------------------------------

bool TacticalDedup::accept(uint8_t msg_seq, uint32_t now_ms) noexcept {
    Entry* target = nullptr;
    for (Entry& entry : entries_) {
        if (entry.used && ((now_ms - entry.ms) >= window_ms_)) {
            entry.used = false; // fenêtre écoulée
        }
        if (entry.used && (entry.seq == msg_seq)) {
            return false; // répétition LoRa du même message
        }
    }
    for (Entry& entry : entries_) {
        if (!entry.used) {
            target = &entry;
            break;
        }
        if ((target == nullptr) || ((now_ms - entry.ms) > (now_ms - target->ms))) {
            target = &entry; // table pleine : la plus ancienne cède
        }
    }
    target->seq = msg_seq;
    target->ms = now_ms;
    target->used = true;
    return true;
}

// ----------------------------------------------------------------------------
// LoraTurnTaking
// ----------------------------------------------------------------------------

void LoraTurnTaking::noteTxDone(uint32_t now_ms) noexcept {
    tx_done_ms_ = now_ms;
    has_tx_done_ = true;
}

void LoraTurnTaking::notePeerHeard(uint32_t now_ms) noexcept {
    peer_ms_ = now_ms;
    has_peer_ = true;
}

void LoraTurnTaking::idle() noexcept {
    waiting_ = false;
    rx_waiting_ = false;
}

bool LoraTurnTaking::timingAllows(uint32_t now_ms, bool want_sync) noexcept {
    if (!waiting_) {
        waiting_ = true;
        wait_start_ms_ = now_ms;
    }
    if (has_tx_done_ && ((now_ms - tx_done_ms_) < cfg_.listen_after_tx_ms)) {
        return false; // fenêtre d'écoute après notre propre émission
    }
    if (!want_sync || (cfg_.sync_max_wait_ms == 0U)) {
        return true;
    }
    if (has_peer_ && ((now_ms - peer_ms_) <= cfg_.sync_window_ms)) {
        return true; // le pair vient d'émettre : il écoute maintenant
    }
    return (now_ms - wait_start_ms_) >= cfg_.sync_max_wait_ms;
}

bool LoraTurnTaking::channelAllows(bool rx_busy, uint32_t now_ms) noexcept {
    if (!rx_busy) {
        rx_waiting_ = false;
        return true;
    }
    if (!rx_waiting_) {
        rx_waiting_ = true;
        rx_start_ms_ = now_ms;
    }
    return (now_ms - rx_start_ms_) >= cfg_.rx_guard_max_ms;
}

// ----------------------------------------------------------------------------
// LoraTxArbiter
// ----------------------------------------------------------------------------

void LoraTxArbiter::queueAlert(AlertFrameV2& frame, bool replaces_waiting) noexcept {
    if (replaces_waiting && queued_knock_) {
        frame.flags |= kAlertFlagPiezoShock;
        if (frame.piezo_shock < queued_piezo_) {
            frame.piezo_shock = queued_piezo_;
        }
    }
    queued_knock_ = (frame.flags & kAlertFlagPiezoShock) != 0U;
    queued_piezo_ = frame.piezo_shock;
    queued_state_ = static_cast<AlertState>(frame.tinyml_state);
    queued_class_ = static_cast<AlertClass>(frame.tinyml_class);
    const bool raised = queued_state_ > sent_state_;
    const bool other_class =
        (queued_state_ == AlertState::Confirmed) && (queued_class_ != sent_class_);
    queued_is_news_ = raised || other_class || queued_knock_;
}

LoraTxArbiter::Turn LoraTxArbiter::next(bool alert_waiting, bool message_waiting) const noexcept {
    if (!message_waiting) {
        return alert_waiting ? Turn::Alert : Turn::None;
    }
    if (!alert_waiting) {
        return Turn::Message;
    }
    if ((queued_state_ == AlertState::Idle) || message_sent_last_) {
        return Turn::Alert;
    }
    return (queued_is_news_ && (overtakes_ < kMaxOvertakes)) ? Turn::Alert : Turn::Message;
}

void LoraTxArbiter::noteAlertSent(bool message_waiting) noexcept {
    sent_state_ = queued_state_;
    sent_class_ = queued_class_;
    queued_is_news_ = false;
    message_sent_last_ = false;
    if (!message_waiting) {
        overtakes_ = 0U;
    } else if (overtakes_ < kMaxOvertakes) {
        ++overtakes_;
    }
}

void LoraTxArbiter::noteMessageSent() noexcept {
    message_sent_last_ = true;
    overtakes_ = 0U;
}

// ----------------------------------------------------------------------------
// TacticalCommandParser
// ----------------------------------------------------------------------------

bool TacticalCommandParser::feed(uint8_t byte, uint32_t now_ms) noexcept {
    if ((len_ > 0U) && ((now_ms - last_byte_ms_) > idle_reset_ms_)) {
        len_ = 0U; // ligne interrompue (câble débranché, écriture partielle)
    }
    last_byte_ms_ = now_ms;
    if (byte == static_cast<uint8_t>('\n')) {
        const bool ready = finishLine();
        len_ = 0U;
        return ready;
    }
    if (byte == static_cast<uint8_t>('\r')) {
        return false;
    }
    if (len_ < kLineMax) {
        line_[len_++] = byte; // au-delà : octets ignorés jusqu'à la fin de ligne
    }
    return false;
}

bool TacticalCommandParser::finishLine() noexcept {
    text_len_ = 0U;
    if (len_ == 0U) {
        return false;
    }
    if ((len_ < kCommandPrefixLen) ||
        (memcmp(line_.data(), kCommandPrefix, kCommandPrefixLen) != 0)) {
        ++ignored_;
        return false;
    }
    text_len_ = static_cast<uint8_t>(copyTacticalText(&line_[kCommandPrefixLen],
                                                      len_ - kCommandPrefixLen, text_.data(),
                                                      text_.size()));
    if (text_len_ == 0U) {
        ++ignored_;
        return false;
    }
    return true;
}

// ----------------------------------------------------------------------------
// TacticalTxQueue
// ----------------------------------------------------------------------------

namespace {

template <typename SlotT>
bool isOlder(const SlotT& a, const SlotT& b) noexcept {
    return static_cast<int32_t>(a.ticket - b.ticket) < 0;
}

} // namespace

bool TacticalTxQueue::push(const uint8_t* frame, size_t len, uint32_t now_ms) noexcept {
    last_due_ = -1; // toute sélection précédente est invalidée
    if ((frame == nullptr) || (len == 0U) || (len > kTacticalMsgMaxSize)) {
        ++dropped_;
        return false;
    }
    Slot* target = nullptr;
    for (Slot& slot : slots_) {
        if (!slot.used) {
            target = &slot;
            break;
        }
    }
    if (target == nullptr) {
        // File pleine : seule une trame déjà émise une fois peut céder sa place.
        for (Slot& slot : slots_) {
            if ((slot.sent > 0U) && ((target == nullptr) || isOlder(slot, *target))) {
                target = &slot;
            }
        }
        if (target == nullptr) {
            ++dropped_;
            return false;
        }
    }
    memcpy(target->bytes.data(), frame, len);
    target->len = static_cast<uint8_t>(len);
    target->sent = 0U;
    target->queued_ms = now_ms;
    target->next_ms = now_ms;
    target->ticket = next_ticket_++;
    target->used = true;
    return true;
}

const uint8_t* TacticalTxQueue::due(uint32_t now_ms, size_t& len) noexcept {
    last_due_ = -1;
    for (size_t i = 0U; i < kCapacity; ++i) {
        Slot& slot = slots_[i];
        if (!slot.used) {
            continue;
        }
        if ((now_ms - slot.queued_ms) > ttl_ms_) {
            if (slot.sent == 0U) {
                ++expired_; // message jamais parti (radio en panne ou saturée)
            }
            slot.used = false;
            continue;
        }
        if (static_cast<int32_t>(now_ms - slot.next_ms) < 0) {
            continue;
        }
        if ((last_due_ < 0) || isOlder(slot, slots_[static_cast<size_t>(last_due_)])) {
            last_due_ = static_cast<int8_t>(i);
        }
    }
    if (last_due_ < 0) {
        return nullptr;
    }
    const Slot& chosen = slots_[static_cast<size_t>(last_due_)];
    len = chosen.len;
    return chosen.bytes.data();
}

void TacticalTxQueue::markSent(uint32_t now_ms) noexcept {
    if (last_due_ < 0) {
        return;
    }
    Slot& slot = slots_[static_cast<size_t>(last_due_)];
    last_due_ = -1;
    if (!slot.used) {
        return;
    }
    ++slot.sent;
    if (slot.sent >= kTransmissions) {
        slot.used = false;
    } else {
        slot.next_ms = now_ms + repeat_ms_;
    }
}

size_t TacticalTxQueue::size() const noexcept {
    size_t count = 0U;
    for (const Slot& slot : slots_) {
        if (slot.used) {
            ++count;
        }
    }
    return count;
}

} // namespace bs::core
