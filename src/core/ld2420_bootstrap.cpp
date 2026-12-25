#include "core/ld2420_bootstrap.h"

namespace bs::core {

namespace {

constexpr uint8_t kCmdHeader[4] = {0xFDU, 0xFCU, 0xFBU, 0xFAU};
constexpr uint8_t kCmdTail[4] = {0x04U, 0x03U, 0x02U, 0x01U};
// Paramètre complémentaire du mode système, repris du pilote ESPHome ld2420.
constexpr uint16_t kSystemModeAuxParam = 0x0038U;

bool timeReached(uint32_t now_ms, uint32_t deadline_ms) noexcept {
    return static_cast<int32_t>(now_ms - deadline_ms) >= 0;
}

void putLe16(uint8_t* p, uint16_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFU);
    p[1] = static_cast<uint8_t>(v >> 8U);
}

} // namespace

size_t buildLd2420Command(uint16_t command, const uint8_t* data, size_t data_len, uint8_t* out,
                          size_t cap) noexcept {
    if (out == nullptr || (data == nullptr && data_len > 0U)) {
        return 0U;
    }
    const size_t total = 4U + 2U + 2U + data_len + 4U;
    if (total > cap || data_len > 0xFFFDU) {
        return 0U;
    }
    size_t pos = 0U;
    for (uint8_t b : kCmdHeader) {
        out[pos++] = b;
    }
    putLe16(&out[pos], static_cast<uint16_t>(data_len + 2U));
    pos += 2U;
    putLe16(&out[pos], command);
    pos += 2U;
    for (size_t i = 0U; i < data_len; ++i) {
        out[pos++] = data[i];
    }
    for (uint8_t b : kCmdTail) {
        out[pos++] = b;
    }
    return pos;
}

Ld2420Bootstrap::Ld2420Bootstrap(const Ld2420BootstrapConfig& config) noexcept : cfg_(config) {}

void Ld2420Bootstrap::start(uint32_t now_ms) noexcept {
    restarted_ = false;
    link_ = RadarLink::Booting;
    deadline_ms_ = now_ms;
    last_step_ms_ = now_ms;
    enterPhase(Phase::EnableConfig);
}

void Ld2420Bootstrap::enterPhase(Phase phase) noexcept {
    phase_ = phase;
    attempts_ = 0U;
    waiting_ = false;
}

size_t Ld2420Bootstrap::sendPhaseCommand(uint32_t now_ms, const Ld2420Parser& parser, uint8_t* out,
                                         size_t cap) noexcept {
    uint8_t data[8];
    size_t data_len = 0U;
    uint16_t command = kLd2420CmdEnableConfig;
    switch (phase_) {
        case Phase::EnableConfig:
            putLe16(&data[0], kLd2420ProtocolVersion);
            data_len = 2U;
            break;
        case Phase::SetMode:
            command = kLd2420CmdWriteSysParam;
            putLe16(&data[0], kLd2420ParamSystemMode);
            putLe16(&data[2], kLd2420SystemModeEnergy);
            putLe16(&data[4], kSystemModeAuxParam);
            data_len = 6U;
            break;
        case Phase::DisableConfig:
            command = kLd2420CmdDisableConfig;
            break;
        case Phase::WaitEnergy:
        case Phase::Restarting:
        case Phase::Done:
            return 0U;
    }
    ++attempts_;
    waiting_ = true;
    ack_base_ = parser.stats().ack_frames;
    deadline_ms_ = now_ms + cfg_.ack_timeout_ms;
    return buildLd2420Command(command, data, data_len, out, cap);
}

size_t Ld2420Bootstrap::fail(uint32_t now_ms, uint8_t* out, size_t cap) noexcept {
    if (!restarted_) {
        restarted_ = true;
        enterPhase(Phase::Restarting);
        deadline_ms_ = now_ms + cfg_.restart_settle_ms;
        return buildLd2420Command(kLd2420CmdRestart, nullptr, 0U, out, cap);
    }
    enterPhase(Phase::Done);
    link_ = RadarLink::Degraded;
    deadline_ms_ = now_ms + cfg_.retry_delay_ms;
    return 0U;
}

void Ld2420Bootstrap::noteEnergyFrame(uint32_t now_ms, uint32_t energy_frames) noexcept {
    enterPhase(Phase::Done);
    link_ = RadarLink::Ready;
    energy_base_ = energy_frames;
    deadline_ms_ = now_ms + cfg_.energy_frame_timeout_ms;
}

size_t Ld2420Bootstrap::step(uint32_t now_ms, const Ld2420Parser& parser, uint8_t* out,
                             size_t cap) noexcept {
    const uint32_t idle_ms = now_ms - last_step_ms_;
    last_step_ms_ = now_ms;
    if (idle_ms > cfg_.pause_ms) {
        deadline_ms_ += idle_ms - cfg_.pause_ms; // UART non lu : ce temps ne compte pas
    }

    switch (phase_) {
        case Phase::Done:
            if (parser.stats().energy_frames != energy_base_) {
                noteEnergyFrame(now_ms, parser.stats().energy_frames);
                return 0U;
            }
            if (!timeReached(now_ms, deadline_ms_)) {
                return 0U;
            }
            // Mode énergie perdu, ou nouvel essai en mode dégradé : ce dernier reste affiché,
            // et ses indices restent pris en compte, tant que l'essai n'a pas abouti.
            if (link_ == RadarLink::Ready) {
                link_ = RadarLink::Booting;
            }
            restarted_ = false;
            ++relaunches_;
            enterPhase(Phase::EnableConfig);
            return sendPhaseCommand(now_ms, parser, out, cap);

        case Phase::Restarting:
            if (timeReached(now_ms, deadline_ms_)) {
                enterPhase(Phase::EnableConfig);
                return sendPhaseCommand(now_ms, parser, out, cap);
            }
            return 0U;

        case Phase::WaitEnergy:
            if (parser.stats().energy_frames != energy_base_) {
                noteEnergyFrame(now_ms, parser.stats().energy_frames);
                return 0U;
            }
            return timeReached(now_ms, deadline_ms_) ? fail(now_ms, out, cap) : 0U;

        case Phase::EnableConfig:
        case Phase::SetMode:
        case Phase::DisableConfig:
            break;
    }

    if (!waiting_) {
        return sendPhaseCommand(now_ms, parser, out, cap);
    }

    const RadarParserStats& st = parser.stats();
    if (st.ack_frames != ack_base_) {
        ack_base_ = st.ack_frames;
        const uint16_t expected = static_cast<uint16_t>(
            ((phase_ == Phase::EnableConfig) ? kLd2420CmdEnableConfig
             : (phase_ == Phase::SetMode)    ? kLd2420CmdWriteSysParam
                                             : kLd2420CmdDisableConfig) |
            kLd2420AckFlag);
        const Ld2420Ack& ack = parser.lastAck();
        if (ack.command == expected && ack.status == 0U) {
            if (phase_ == Phase::DisableConfig) {
                enterPhase(Phase::WaitEnergy);
                energy_base_ = st.energy_frames;
                deadline_ms_ = now_ms + cfg_.energy_frame_timeout_ms;
                return 0U;
            }
            enterPhase((phase_ == Phase::EnableConfig) ? Phase::SetMode : Phase::DisableConfig);
            return sendPhaseCommand(now_ms, parser, out, cap);
        }
    }

    if (!timeReached(now_ms, deadline_ms_)) {
        return 0U;
    }
    if (attempts_ < cfg_.max_attempts) {
        return sendPhaseCommand(now_ms, parser, out, cap);
    }
    return fail(now_ms, out, cap);
}

} // namespace bs::core
