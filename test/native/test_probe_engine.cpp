#include <string.h>

#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "test_harness.h"

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameType;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::ProbeDecision;
using bs::core::ProbeEngine;
using bs::core::RadarReading;
using bs::core::RadarTargetState;

// Trames réelles data/radar_bench/ (cf. test_tinyml_classifier.cpp).
RadarReading dynamicReading(uint32_t ts) {
    RadarReading r{};
    r.timestamp_ms = ts;
    r.distance_cm = 90U;
    r.state = RadarTargetState::Moving;
    r.has_gate_energies = true;
    r.gate_energies = {11773, 18845, 35730, 1429, 481, 130, 205, 81, 29, 29, 26, 20, 18, 13, 17, 13};
    return r;
}

RadarReading staticReading(uint32_t ts) {
    RadarReading r{};
    r.timestamp_ms = ts;
    r.distance_cm = 47U;
    r.state = RadarTargetState::Static;
    r.has_gate_energies = true;
    r.gate_energies = {14402, 53672, 29665, 205, 464, 130, 100, 74, 40, 29, 20, 25, 13, 16, 18, 13};
    return r;
}

RadarReading absentReading(uint32_t ts) {
    RadarReading r{};
    r.timestamp_ms = ts;
    r.distance_cm = 105U;
    r.state = RadarTargetState::None;
    r.has_gate_energies = true;
    r.gate_energies = {14485, 3940, 58, 10, 10, 20, 10, 10, 13, 13, 16, 16, 13, 10, 16, 10};
    return r;
}

// Feed IMU calme pendant `duration_ms` (pas de 10 ms).
void settleImu(ProbeEngine& e, uint32_t from_ms, uint32_t duration_ms) {
    for (uint32_t t = from_ms; t <= from_ms + duration_ms; t += 10U) {
        e.feedImuAccel(0, 0, 1000, t);
    }
}

void test_engine_idle_heartbeat_and_seq(bs::test::SuiteContext& ctx) {
    ProbeEngine e(7U);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(0U, f));
    BS_TEST_CHECK(ctx, f.type == static_cast<uint8_t>(AlertFrameType::Heartbeat));
    BS_TEST_CHECK(ctx, f.node_id == 7U && f.seq == 0U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagRadarLost) != 0U);
    BS_TEST_CHECK(ctx, f.dist_cm == bs::core::kAlertDistUnknown);
    BS_TEST_CHECK(ctx, !e.poll(bs::hw::kLoraHeartbeatMs - 1U, f));
    BS_TEST_CHECK(ctx, e.poll(bs::hw::kLoraHeartbeatMs, f));
    BS_TEST_CHECK(ctx, f.seq == 1U);
    uint8_t buf[bs::core::kAlertFrameSize];
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, buf, sizeof(buf)) == bs::core::AlertFrameStatus::Ok);
}

void test_engine_dynamic_presence_debounce(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    e.feedRadarReading(dynamicReading(100U), 100U);
    BS_TEST_CHECK(ctx, e.evaluate(100U).state == AlertState::Suspect);
    e.feedRadarReading(dynamicReading(150U), 150U);
    BS_TEST_CHECK(ctx, e.evaluate(150U).state == AlertState::Suspect);
    e.feedRadarReading(dynamicReading(200U), 200U);
    const ProbeDecision d = e.evaluate(200U);
    BS_TEST_CHECK(ctx, d.state == AlertState::Confirmed && d.cls == AlertClass::Presence);
    BS_TEST_CHECK(ctx, d.confidence_pct == 98U);

    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(200U, f));
    BS_TEST_CHECK(ctx, f.type == static_cast<uint8_t>(AlertFrameType::Alert));
    BS_TEST_CHECK(ctx, f.tinyml_class == static_cast<uint8_t>(AlertClass::Presence));
    BS_TEST_CHECK(ctx, f.dist_cm == 90U && f.radar_state == 1U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagRadarLost) == 0U);
    BS_TEST_CHECK(ctx, bs::core::validateAlertFrame(f) == bs::core::AlertFrameStatus::Ok);
    // Anti-rafale : pas de trame avant la fin du cooldown.
    BS_TEST_CHECK(ctx, !e.poll(200U + bs::hw::kLoraAlertCooldownMs - 1U, f));
    e.feedRadarReading(dynamicReading(650U), 650U);
    BS_TEST_CHECK(ctx, e.poll(200U + bs::hw::kLoraAlertCooldownMs, f));
}

void test_engine_static_vital_sign_and_clear(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    uint32_t t = 0U;
    for (int i = 0; i < 3; ++i) {
        t += 100U;
        e.feedRadarReading(staticReading(t), t);
    }
    ProbeDecision d = e.evaluate(t);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::VitalSign && d.state == AlertState::Confirmed);
    // 4 « absent » : on reste confirmé (hystérésis) ; le 5e ramène au repos.
    for (int i = 0; i < 4; ++i) {
        t += 100U;
        e.feedRadarReading(absentReading(t), t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(t).state == AlertState::Confirmed);
    t += 100U;
    e.feedRadarReading(absentReading(t), t);
    BS_TEST_CHECK(ctx, e.evaluate(t).state == AlertState::Idle);
}

void test_engine_single_false_positive_and_class_flip(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    e.feedRadarReading(dynamicReading(100U), 100U);
    e.feedRadarReading(absentReading(150U), 150U);
    e.feedRadarReading(dynamicReading(200U), 200U);
    e.feedRadarReading(dynamicReading(250U), 250U);
    BS_TEST_CHECK(ctx, e.evaluate(250U).state == AlertState::Suspect); // série cassée
    e.feedRadarReading(dynamicReading(300U), 300U);
    e.feedRadarReading(staticReading(350U), 350U); // changement de classe -> Suspect
    const ProbeDecision d = e.evaluate(350U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::VitalSign && d.state == AlertState::Suspect);
}

void test_engine_radar_timeout_resets(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    for (uint32_t t = 100U; t <= 300U; t += 100U) {
        e.feedRadarReading(dynamicReading(t), t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(300U).state == AlertState::Confirmed);
    const uint32_t late = 300U + bs::hw::kRadarSignalTimeoutMs + 1U;
    BS_TEST_CHECK(ctx, e.evaluate(late).state == AlertState::Idle);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(late, f));
    BS_TEST_CHECK(ctx, f.type == static_cast<uint8_t>(AlertFrameType::Heartbeat));
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagRadarLost) != 0U);
    BS_TEST_CHECK(ctx, f.dist_cm == bs::core::kAlertDistUnknown);
}

void test_engine_piezo_knock_single_double_and_expiry(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    e.feedPiezoPeak(2000U, 700U);
    ProbeDecision d = e.evaluate(700U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(50U, 750U);
    e.feedPiezoPeak(1800U, 1000U);
    d = e.evaluate(1000U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(1000U, f));
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagPiezoShock) != 0U);
    BS_TEST_CHECK(ctx, f.piezo_shock == 2000U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagImuStable) != 0U);
    // Expiration de la fenêtre de corrélation.
    BS_TEST_CHECK(ctx, e.evaluate(1000U + 3001U + 700U).state == AlertState::Idle);
}

void test_engine_piezo_sustained_and_rebound_rejected(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    e.feedPiezoPeak(2000U, 700U);
    e.feedPiezoPeak(2000U, 732U); // vibration soutenue : pas de front montant
    e.feedPiezoPeak(2000U, 764U);
    BS_TEST_CHECK(ctx, e.evaluate(764U).state == AlertState::Suspect);
    e.feedPiezoPeak(100U, 796U);
    e.feedPiezoPeak(2000U, 800U); // rebond < 150 ms : ignoré
    BS_TEST_CHECK(ctx, e.evaluate(800U).state == AlertState::Suspect);
    e.feedPiezoPeak(100U, 830U);
    e.feedPiezoPeak(449U, 900U); // sous le seuil
    BS_TEST_CHECK(ctx, e.evaluate(900U).state == AlertState::Suspect);
}

void test_engine_piezo_threshold_lmc6482(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    BS_TEST_CHECK(ctx, (bs::core::ProbeEngineConfig{}.piezo_threshold == 450U));
    settleImu(e, 0U, 600U);
    // Bruit de fond mesuré derrière le LMC6482AIN (max 198) : jamais un coup.
    for (uint32_t t = 620U; t <= 1000U; t += 32U) {
        e.feedPiezoPeak((t & 64U) != 0U ? 198U : 108U, t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(1000U).state == AlertState::Idle);
    // Frappe légère pile au seuil puis seconde frappe : Confirmed.
    e.feedPiezoPeak(450U, 1032U);
    ProbeDecision d = e.evaluate(1032U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(108U, 1064U);
    e.feedPiezoPeak(503U, 1300U);
    d = e.evaluate(1300U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

void test_engine_imu_motion_blocks_knock_and_freezes_radar(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    BS_TEST_CHECK(ctx, e.isImuStable(600U));
    e.feedImuAccel(500, 0, 1000, 610U); // secousse
    BS_TEST_CHECK(ctx, !e.isImuStable(620U));
    e.feedPiezoPeak(3000U, 630U);
    BS_TEST_CHECK(ctx, e.evaluate(630U).state == AlertState::Idle);
    // Radar gelé tant que la Sonde bouge.
    e.feedRadarReading(dynamicReading(640U), 640U);
    e.feedRadarReading(dynamicReading(650U), 650U);
    e.feedRadarReading(dynamicReading(660U), 660U);
    BS_TEST_CHECK(ctx, e.evaluate(660U).state == AlertState::Idle);
    // Retour au calme : stable après 500 ms, le radar compte de nouveau.
    e.feedImuAccel(500, 0, 1000, 670U);
    settleImu(e, 680U, 600U);
    e.feedRadarReading(dynamicReading(1300U), 1300U);
    BS_TEST_CHECK(ctx, e.evaluate(1300U).state == AlertState::Suspect);
    // IMU muet -> non stable.
    BS_TEST_CHECK(ctx, !e.isImuStable(1300U + 1001U));
}

void test_engine_knock_corroborates_radar(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    e.feedRadarReading(staticReading(700U), 700U);
    BS_TEST_CHECK(ctx, e.evaluate(700U).state == AlertState::Suspect);
    e.feedPiezoPeak(1500U, 710U);
    const ProbeDecision d = e.evaluate(710U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::VitalSign && d.state == AlertState::Confirmed);
    BS_TEST_CHECK(ctx, d.confidence_pct == 99U);
}

void test_engine_ble_count_and_ascii_bytes(bs::test::SuiteContext& ctx) {
    ProbeEngine e(2U);
    e.feedBleCount(1000U, 0U);
    // Un cycle ASCII = « ON » (vote) + « Range » (distance seule) : 3 observations.
    const char* const text = "ON\r\nRange 120\r\nON\r\nRange 120\r\nON\r\nRange 120\r\n";
    const size_t n = e.feedRadarBytes(reinterpret_cast<const uint8_t*>(text), strlen(text), 100U);
    BS_TEST_CHECK(ctx, n == 3U);
    BS_TEST_CHECK(ctx, e.feedRadarBytes(nullptr, 4U, 100U) == 0U);
    // Sans énergies de portes : repli sur l'état radar (PresentSimple -> Presence).
    const ProbeDecision d = e.evaluate(100U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::Presence && d.state == AlertState::Confirmed);
    BS_TEST_CHECK(ctx, d.confidence_pct == 60U);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(100U, f));
    BS_TEST_CHECK(ctx, f.ble_count == 255U && (f.flags & bs::core::kAlertFlagBleDevices) != 0U);
    BS_TEST_CHECK(ctx, f.dist_cm == 120U);
}

void test_engine_reset_keeps_identity(bs::test::SuiteContext& ctx) {
    ProbeEngine e(9U);
    e.feedRadarReading(dynamicReading(100U), 100U);
    e.reset(5000U);
    BS_TEST_CHECK(ctx, e.evaluate(5000U).state == AlertState::Idle);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(5000U, f));
    BS_TEST_CHECK(ctx, f.node_id == 9U && f.seq == 0U);
}

} // namespace

int run_probe_engine_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "engine_idle_heartbeat_and_seq", test_engine_idle_heartbeat_and_seq);
    bs::test::runTestCase(ctx, "engine_dynamic_presence_debounce", test_engine_dynamic_presence_debounce);
    bs::test::runTestCase(ctx, "engine_static_vital_sign_and_clear", test_engine_static_vital_sign_and_clear);
    bs::test::runTestCase(ctx, "engine_single_false_positive_and_class_flip",
                          test_engine_single_false_positive_and_class_flip);
    bs::test::runTestCase(ctx, "engine_radar_timeout_resets", test_engine_radar_timeout_resets);
    bs::test::runTestCase(ctx, "engine_piezo_knock_single_double_and_expiry",
                          test_engine_piezo_knock_single_double_and_expiry);
    bs::test::runTestCase(ctx, "engine_piezo_sustained_and_rebound_rejected",
                          test_engine_piezo_sustained_and_rebound_rejected);
    bs::test::runTestCase(ctx, "engine_piezo_threshold_lmc6482", test_engine_piezo_threshold_lmc6482);
    bs::test::runTestCase(ctx, "engine_imu_motion_blocks_knock_and_freezes_radar",
                          test_engine_imu_motion_blocks_knock_and_freezes_radar);
    bs::test::runTestCase(ctx, "engine_knock_corroborates_radar", test_engine_knock_corroborates_radar);
    bs::test::runTestCase(ctx, "engine_ble_count_and_ascii_bytes", test_engine_ble_count_and_ascii_bytes);
    bs::test::runTestCase(ctx, "engine_reset_keeps_identity", test_engine_reset_keeps_identity);
    return ctx.failures;
}
