#include <string.h>

#include "config.h"
#include "core/ld2420_parser.h"
#include "test_harness.h"

namespace {

using bs::core::Ld2420Parser;
using bs::core::RadarTargetState;

size_t feedAscii(Ld2420Parser& parser, const char* text, uint32_t now_ms) noexcept {
    return parser.feedBuffer(reinterpret_cast<const uint8_t*>(text), strlen(text), now_ms);
}

void test_ld2420_initial_state_and_empty_buffer(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(100U);

    BS_TEST_CHECK(ctx, !parser.hasReading());
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 0U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::None);
    BS_TEST_CHECK(ctx, !parser.latest().has_gate_energies);
    for (size_t i = 0U; i < bs::core::kLd2420GateCount; ++i) {
        BS_TEST_CHECK(ctx, parser.latest().gate_energies[i] == 0U);
    }
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 0U);

    const uint8_t dummy = 0x00U;
    BS_TEST_CHECK(ctx, parser.feedBuffer(nullptr, 8U, 150U) == 0U);
    BS_TEST_CHECK(ctx, parser.feedBuffer(&dummy, 0U, 150U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
}

void test_ld2420_signal_lost_boot_reset_and_wraparound(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);
    const uint32_t timeout = bs::hw::kRadarSignalTimeoutMs;

    BS_TEST_CHECK(ctx, !parser.isSignalLost(0U, timeout));
    BS_TEST_CHECK(ctx, !parser.isSignalLost(3000U, timeout));
    BS_TEST_CHECK(ctx, parser.isSignalLost(3001U, timeout));

    // Wrap-around before any reading (origin_ms_ = 0xFFFFFF00U)
    parser.reset(0xFFFFFF00U);
    BS_TEST_CHECK(ctx, !parser.isSignalLost(0x00000500U, timeout));
    BS_TEST_CHECK(ctx, !parser.isSignalLost(0xFFFFFF00U + 3000U, timeout));
    BS_TEST_CHECK(ctx, parser.isSignalLost(0xFFFFFF00U + 3001U, timeout));

    // Wrap-around with an active reading (latest().timestamp_ms = 0xFFFFFF00U -> 0x00000500U)
    parser.reset(0U);
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 120\r\n", 0xFFFFFF00U) == 1U);
    BS_TEST_CHECK(ctx, parser.hasReading());
    BS_TEST_CHECK(ctx, !parser.isSignalLost(0x00000500U, timeout));
    BS_TEST_CHECK(ctx, !parser.isSignalLost(0xFFFFFF00U + 3000U, timeout));
    BS_TEST_CHECK(ctx, parser.isSignalLost(0xFFFFFF00U + 3001U, timeout));
}

void test_ld2420_ascii_nominal_sequence_no_flicker(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // First message since boot/reset is "ON\r\n": initializes distance_cm to 0
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\n", 50U) == 1U);
#if BS_DIAG_TEXT
    BS_TEST_CHECK(ctx, parser.latestFrameBytes() == 4U);
#endif
    BS_TEST_CHECK(ctx, parser.hasReading());
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "OFF\r\n", 100U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::None);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 100U);
    BS_TEST_CHECK(ctx, !parser.latest().has_gate_energies);

    // Transition None -> PresentSimple initializes distance_cm to 0
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\n", 200U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);

    // Range updates distance_cm
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 145\r\n", 300U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 145U);

    // Repeated ON while already PresentSimple preserves distance_cm = 145 (no flicker)
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\n", 400U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 145U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 400U);

    // LF without CR, suffix "cm" and trailing spaces/tabs
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 92\n", 500U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 92U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 310cm\r\n", 600U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 310U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 1200 cm  \t\r\n", 650U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 1200U);

    // OFF resets state to None and distance_cm to 0
    BS_TEST_CHECK(ctx, feedAscii(parser, "OFF   \n", 700U) == 1U);
#if BS_DIAG_TEXT
    BS_TEST_CHECK(ctx, parser.latestFrameBytes() == 7U);
#endif
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::None);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);

    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 9U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 0U);
}

void test_ld2420_ascii_multiframe_bytewise_and_signal_recovery(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);
    const uint32_t timeout = bs::hw::kRadarSignalTimeoutMs;

    BS_TEST_CHECK(ctx, parser.isSignalLost(3500U, timeout));

    // Multi-frame in single feedBuffer returns 2 and consolidates latest()
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\nRange 75\r\n", 3500U) == 2U);
    BS_TEST_CHECK(ctx, !parser.isSignalLost(3500U, timeout));
    BS_TEST_CHECK(ctx, !parser.isSignalLost(6500U, timeout));
    BS_TEST_CHECK(ctx, parser.isSignalLost(6501U, timeout));
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 75U);

    // Byte-by-byte feeding only returns true on the terminating '\n'
    const char split_frame[] = "Range 205\r\n";
    const size_t n = strlen(split_frame);
    for (size_t i = 0U; i < n - 1U; ++i) {
        BS_TEST_CHECK(ctx, !parser.feedByte(static_cast<uint8_t>(split_frame[i]),
                                            7000U + static_cast<uint32_t>(i)));
    }
    BS_TEST_CHECK(ctx, parser.feedByte(static_cast<uint8_t>(split_frame[n - 1U]), 7020U));
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 205U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 7020U);
    BS_TEST_CHECK(ctx, !parser.isSignalLost(7020U, timeout));

    // Reset clears hasReading, latest and stats, and subsequent "ON\r\n" starts at 0 cm
    parser.reset(8000U);
    BS_TEST_CHECK(ctx, !parser.hasReading());
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 0U);
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\n", 8100U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
}

void test_ld2420_ascii_rejection_and_overflow_bounds(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // Establish valid baseline reading
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 250\r\n", 100U) == 1U);

    // Isolated empty lines (\r\n or \n) do not increment invalid_frames
    BS_TEST_CHECK(ctx, feedAscii(parser, "\r\n\n\r\n", 150U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);

    // Malformed lines increment invalid_frames without overwriting latest()
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range abc\r\n", 200U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 1U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 1500\r\n", 250U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 2U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range \r\n", 260U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 3U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range  100\r\n", 265U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 4U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 100m\r\n", 270U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 5U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "\r\rON\r\n", 275U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 6U);

    BS_TEST_CHECK(ctx, feedAscii(parser, "UNKNOWN\r\n", 280U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 7U);

    // Overflow line (> 32 bytes without '\n') increments invalid_frames ONCE and recovers at '\n'
    const char long_line[] = "Range 100                                           \r\nRange 320\r\n";
    BS_TEST_CHECK(ctx, feedAscii(parser, long_line, 300U) == 1U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 8U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 2U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 320U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 300U);
}

void test_ld2420_binary_energy_states_and_embedded_magic_bytes(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // 35-byte payload (0x0023): Moving (0x01), distance = 0x012C = 300 cm,
    // Gate 0..1 = 0xF3F4 (62452), 0xF1F2 (61938) -> bytes F4 F3 F2 F1 inside payload!
    const uint8_t moving_frame[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x23U, 0x00U,
        0x01U,
        0x2CU, 0x01U,
        0xF4U, 0xF3U,
        0xF2U, 0xF1U,
        0x0AU, 0x00U,
        0x14U, 0x00U,
        0x1EU, 0x00U,
        0x28U, 0x00U,
        0x32U, 0x00U,
        0x3CU, 0x00U,
        0x46U, 0x00U,
        0x50U, 0x00U,
        0x5AU, 0x00U,
        0x64U, 0x00U,
        0xC8U, 0x00U,
        0x2CU, 0x01U,
        0x90U, 0x01U,
        0xF4U, 0x01U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };

    BS_TEST_CHECK(ctx, parser.feedBuffer(moving_frame, sizeof(moving_frame), 500U) == 1U);
#if BS_DIAG_TEXT
    BS_TEST_CHECK(ctx, parser.latestFrameBytes() == sizeof(moving_frame));
#endif
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Moving);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 300U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 500U);
    BS_TEST_CHECK(ctx, parser.latest().has_gate_energies);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[0] == 62452U);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[1] == 61938U);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[2] == 10U);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[15] == 500U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 0U);

    // Compact 3-byte binary report (Static = 0x02, distance = 180 cm): has_gate_energies becomes false & zeroed
    const uint8_t static_short_frame[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x02U,
        0xB4U, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(static_short_frame, sizeof(static_short_frame), 600U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Static);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 180U);
    BS_TEST_CHECK(ctx, !parser.latest().has_gate_energies);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[0] == 0U);

    // State None (0x00) with non-zero raw_distance_cm (95 cm) normalizes distance_cm to 0
    const uint8_t none_frame[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x23U, 0x00U,
        0x00U,
        0x5FU, 0x00U,
        0x05U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
        0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
        0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
        0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(none_frame, sizeof(none_frame), 700U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::None);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
    BS_TEST_CHECK(ctx, parser.latest().has_gate_energies);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[0] == 5U);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[15] == 7U);
}

void test_ld2420_ack_ignored_and_dynamic_bimode_switch(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // Start in ASCII mode
    BS_TEST_CHECK(ctx, feedAscii(parser, "Range 160\r\n", 100U) == 1U);

    // Interleaved command ACK frame (FD FC FB FA ... 04 03 02 01): silently ignored
    const uint8_t ack_frame[] = {
        0xFDU, 0xFCU, 0xFBU, 0xFAU,
        0x04U, 0x00U,
        0xFFU, 0x01U, 0x00U, 0x00U,
        0x04U, 0x03U, 0x02U, 0x01U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(ack_frame, sizeof(ack_frame), 150U) == 0U);
#if BS_DIAG_TEXT
    BS_TEST_CHECK(ctx, parser.latestFrameBytes() == 11U);
#endif
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 160U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 100U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 1U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);

    // Switch seamlessly to Binary mode without reset
    const uint8_t bin_moving[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x01U,
        0xFAU, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(bin_moving, sizeof(bin_moving), 200U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Moving);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 250U);

    // Switch back to ASCII "ON\r\n" from Moving: must initialize distance_cm to 0 (not 250)
    BS_TEST_CHECK(ctx, feedAscii(parser, "ON\r\n", 300U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 0U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 3U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
}

void test_ld2420_binary_invalid_bounds_and_preserving_latest(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // Seed valid reading (Static, 220 cm)
    const uint8_t baseline[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x02U,
        0xDCU, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(baseline, sizeof(baseline), 100U) == 1U);

    // 1. Oversized length (0xFFFF > 64): invalid_frames++, resync_count++
    const uint8_t bad_len_max[] = {0xF4U, 0xF3U, 0xF2U, 0xF1U, 0xFFU, 0xFFU};
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_len_max, sizeof(bad_len_max), 200U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 1U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 1U);

    // 2. Undersized data length (2 < 3): invalid_frames++, resync_count++
    const uint8_t bad_len_min[] = {0xF4U, 0xF3U, 0xF2U, 0xF1U, 0x02U, 0x00U};
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_len_min, sizeof(bad_len_min), 210U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 2U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 2U);

    // 3. Oversized ACK length (65 > 64): invalid_frames++, resync_count++
    const uint8_t bad_ack_len[] = {0xFDU, 0xFCU, 0xFBU, 0xFAU, 0x41U, 0x00U};
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_ack_len, sizeof(bad_ack_len), 220U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 3U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 3U);

    // 4. Unknown status (0x09) with valid tail: invalid_frames++
    const uint8_t bad_status[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x09U,
        0x64U, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_status, sizeof(bad_status), 230U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 4U);

    // 5. Out-of-bounds distance (1201 cm > 1200 cm) with valid tail: invalid_frames++
    const uint8_t bad_range[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x01U,
        0xB1U, 0x04U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_range, sizeof(bad_range), 240U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 5U);

    // 6. Corrupted tail: invalid_frames++, resync_count++
    const uint8_t bad_tail[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x01U,
        0x64U, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0x00U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(bad_tail, sizeof(bad_tail), 250U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 6U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 4U);

    // 7. Subsequent >32-byte ASCII overflow after binary rejection MUST still increment invalid_frames!
    const char overflow_after_bin_err[] = "Range 100                                           \r\n";
    BS_TEST_CHECK(ctx, feedAscii(parser, overflow_after_bin_err, 260U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 7U);

    // Baseline reading must remain completely intact
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Static);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 220U);
    BS_TEST_CHECK(ctx, parser.latest().timestamp_ms == 100U);
}

void test_ld2420_resync_truncated_binary_noise_and_ascii_preemption(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);

    // Case 1: Truncated 35-byte binary frame interrupted after 8 payload bytes by a valid 35-byte frame.
    const uint8_t truncated_then_valid[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x23U, 0x00U,
        0x01U, 0x50U, 0x00U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U,
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x23U, 0x00U,
        0x01U,
        0x9FU, 0x01U,
        0x01U, 0x00U, 0x02U, 0x00U, 0x03U, 0x00U, 0x04U, 0x00U,
        0x05U, 0x00U, 0x06U, 0x00U, 0x07U, 0x00U, 0x08U, 0x00U,
        0x09U, 0x00U, 0x0AU, 0x00U, 0x0BU, 0x00U, 0x0CU, 0x00U,
        0x0DU, 0x00U, 0x0EU, 0x00U, 0x0FU, 0x00U, 0x10U, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };

    BS_TEST_CHECK(ctx, parser.feedBuffer(truncated_then_valid, sizeof(truncated_then_valid), 1000U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Moving);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 415U);
    BS_TEST_CHECK(ctx, parser.latest().has_gate_energies);
    BS_TEST_CHECK(ctx, parser.latest().gate_energies[15] == 16U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 1U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 1U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 1U);

    // Case 2: New header straddling the end of a corrupted tail (last 2 tail bytes = F4 F3)
    const uint8_t straddling_tail_and_valid[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x01U, 0x64U, 0x00U,
        0xF8U, 0xF7U, 0xF4U, 0xF3U,
        0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x02U, 0xFEU, 0x01U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx,
                  parser.feedBuffer(straddling_tail_and_valid, sizeof(straddling_tail_and_valid), 1200U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Static);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 510U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 2U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 2U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 2U);

    // Case 3: Burst of serial noise (including false 0xF4 prefix) penalized ONCE before valid frame
    const uint8_t noise_then_valid[] = {
        0xDEU, 0xADU, 0xBEU, 0xEFU, 0xF4U, 0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x01U, 0x8CU, 0x00U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(noise_then_valid, sizeof(noise_then_valid), 1400U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 140U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 3U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 3U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 3U);

    // Case 4: Overflowed ASCII line (> 32 bytes without '\n') immediately preempted by binary header
    const char overflow_prefix[] = "Range 999                         ";
    BS_TEST_CHECK(ctx, feedAscii(parser, overflow_prefix, 1500U) == 0U);
    const uint8_t preempting_bin[] = {
        0xF4U, 0xF3U, 0xF2U, 0xF1U,
        0x03U, 0x00U,
        0x02U, 0x3AU, 0x01U,
        0xF8U, 0xF7U, 0xF6U, 0xF5U,
    };
    BS_TEST_CHECK(ctx, parser.feedBuffer(preempting_bin, sizeof(preempting_bin), 1550U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::Static);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 314U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 4U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 4U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 4U);

    // Case 5: Broken binary header prefix terminated by '\n' (0xF4 '\n') must NOT swallow next ASCII frame
    const uint8_t broken_prefix_then_ascii[] = {
        0xF4U, static_cast<uint8_t>('\n'),
        static_cast<uint8_t>('R'), static_cast<uint8_t>('a'), static_cast<uint8_t>('n'),
        static_cast<uint8_t>('g'), static_cast<uint8_t>('e'), static_cast<uint8_t>(' '),
        static_cast<uint8_t>('8'), static_cast<uint8_t>('8'), static_cast<uint8_t>('\r'),
        static_cast<uint8_t>('\n'),
    };
    BS_TEST_CHECK(
        ctx,
        parser.feedBuffer(broken_prefix_then_ascii, sizeof(broken_prefix_then_ascii), 1600U) == 1U);
    BS_TEST_CHECK(ctx, parser.latest().state == RadarTargetState::PresentSimple);
    BS_TEST_CHECK(ctx, parser.latest().distance_cm == 88U);
    BS_TEST_CHECK(ctx, parser.stats().valid_frames == 5U);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 5U);
    BS_TEST_CHECK(ctx, parser.stats().resync_count == 5U);
}

} // namespace

int run_ld2420_parser_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "ld2420_initial_state_and_empty_buffer",
                          test_ld2420_initial_state_and_empty_buffer);
    bs::test::runTestCase(ctx, "ld2420_signal_lost_boot_reset_and_wraparound",
                          test_ld2420_signal_lost_boot_reset_and_wraparound);
    bs::test::runTestCase(ctx, "ld2420_ascii_nominal_sequence_no_flicker",
                          test_ld2420_ascii_nominal_sequence_no_flicker);
    bs::test::runTestCase(ctx, "ld2420_ascii_multiframe_bytewise_and_signal_recovery",
                          test_ld2420_ascii_multiframe_bytewise_and_signal_recovery);
    bs::test::runTestCase(ctx, "ld2420_ascii_rejection_and_overflow_bounds",
                          test_ld2420_ascii_rejection_and_overflow_bounds);
    bs::test::runTestCase(ctx, "ld2420_binary_energy_states_and_embedded_magic_bytes",
                          test_ld2420_binary_energy_states_and_embedded_magic_bytes);
    bs::test::runTestCase(ctx, "ld2420_ack_ignored_and_dynamic_bimode_switch",
                          test_ld2420_ack_ignored_and_dynamic_bimode_switch);
    bs::test::runTestCase(ctx, "ld2420_binary_invalid_bounds_and_preserving_latest",
                          test_ld2420_binary_invalid_bounds_and_preserving_latest);
    bs::test::runTestCase(ctx, "ld2420_resync_truncated_binary_noise_and_ascii_preemption",
                          test_ld2420_resync_truncated_binary_noise_and_ascii_preemption);
    return ctx.failures;
}
