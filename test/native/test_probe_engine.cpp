#include <string.h>

#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "test_harness.h"

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameType;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::ImuState;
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
    BS_TEST_CHECK(ctx, e.evaluate(700U).state == AlertState::Idle); // coup frais : il mûrit
    e.feedPiezoPeak(50U, 750U);
    ProbeDecision d = e.evaluate(850U); // knock_settle_ms sans secousse
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(1800U, 1000U);
    d = e.evaluate(1000U); // second coup frais : le premier reste acquis
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    d = e.evaluate(1150U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(1150U, f));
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
    e.feedPiezoPeak(100U, 796U);
    e.feedPiezoPeak(2000U, 800U); // rebond < 150 ms : ignoré
    BS_TEST_CHECK(ctx, e.evaluate(800U).state == AlertState::Idle); // coup encore frais
    e.feedPiezoPeak(100U, 830U);
    BS_TEST_CHECK(ctx, e.evaluate(850U).state == AlertState::Suspect); // un seul coup compté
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
    // Frappe légère pile au seuil puis seconde frappe : Confirmed (chacune une fois mûre).
    e.feedPiezoPeak(450U, 1032U);
    e.feedPiezoPeak(108U, 1064U);
    ProbeDecision d = e.evaluate(1182U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(503U, 1300U);
    d = e.evaluate(1450U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

void test_engine_imu_motion_blocks_knock_and_freezes_radar(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    BS_TEST_CHECK(ctx, e.isImuStable(600U));
    e.feedImuAccel(500, 0, 1000, 610U); // secousse sans coup
    // En attente knock_jolt_window_ms : un front piézo pourrait encore l'expliquer.
    BS_TEST_CHECK(ctx, e.isImuStable(660U));
    BS_TEST_CHECK(ctx, !e.isImuStable(661U)); // inexpliquée : la Sonde bouge
    e.feedPiezoPeak(3000U, 670U);             // coup trop tardif : rejeté
    BS_TEST_CHECK(ctx, e.evaluate(670U).state == AlertState::Idle);
    // Radar gelé tant que la Sonde bouge.
    e.feedRadarReading(dynamicReading(680U), 680U);
    e.feedRadarReading(dynamicReading(690U), 690U);
    e.feedRadarReading(dynamicReading(700U), 700U);
    BS_TEST_CHECK(ctx, e.evaluate(700U).state == AlertState::Idle);
    // Retour au calme : stable 500 ms après la dernière secousse (720), le radar revote.
    e.feedImuAccel(500, 0, 1000, 710U);
    settleImu(e, 720U, 600U);
    e.feedRadarReading(dynamicReading(1330U), 1330U);
    BS_TEST_CHECK(ctx, e.evaluate(1330U).state == AlertState::Suspect);
    // IMU muet -> non stable.
    BS_TEST_CHECK(ctx, !e.isImuStable(1330U + 1001U));
}

void test_engine_knock_corroborates_radar(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    e.feedRadarReading(staticReading(700U), 700U);
    BS_TEST_CHECK(ctx, e.evaluate(700U).state == AlertState::Suspect);
    e.feedPiezoPeak(1500U, 710U);
    BS_TEST_CHECK(ctx, e.evaluate(710U).state == AlertState::Suspect); // coup frais
    const ProbeDecision d = e.evaluate(860U);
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

// ---------------------------------------------------------------------------
// Banc simulé dans l'ordre de probeLoop() : radar (100 ms), IMU (100 Hz), fenêtre piézo
// (32 ms, crête de repos 130), puis poll() à chaque milliseconde (cas des bancs v2 et v3).
// ---------------------------------------------------------------------------
enum class BenchRadar : uint8_t { None, Continuous, SingleSuspect };

struct BenchKnock {
    uint32_t at_ms;
    uint16_t peak;
    bool clipped;
    bool jolt;        // le coup secoue la Sonde : +120 mg au 1er échantillon >= coup + 5 ms (DLPF)
    uint32_t lift_ms; // main qui quitte la table : ±90 mg sur [coup + lift_ms, +30 ms[ ; 0 = aucune
};

struct BenchScenario {
    const BenchKnock* knocks;
    size_t knock_count;
    BenchRadar radar;          // Continuous : opérateur vu ; SingleSuspect : 1 lecture à 3 s
    uint32_t handling_from_ms; // manipulation continue (±300 mg) sur [from, to)
    uint32_t handling_to_ms;
    uint32_t observe_from_ms;  // trames et état IMU analysés à partir d'ici
    uint32_t end_ms;
};

struct BenchRun {
    uint32_t knock_confirmed_ms = 0U; // 1re trame frappe/CONFIRMED (0 = jamais)
    bool confirmed = false;           // une trame CONFIRMED, toute classe
    bool knock_class = false;         // une trame de classe frappe
    uint32_t moving_ms = 0U;          // 1er instant « Sonde en mouvement » (0 = jamais)
    uint32_t last_shake_ms = 0U;      // dernier échantillon IMU au-dessus de 80 mg
    bool choc = false;                // bit CHOC vu
};

constexpr size_t kBenchMaxKnocks = 4U;

BenchRun runBench(const BenchScenario& s) {
    ProbeEngine e(1U);
    BenchRun out{};
    int16_t prev_az = 1000;
    bool jolt_done[kBenchMaxKnocks] = {false, false, false, false};
    const size_t count = (s.knock_count < kBenchMaxKnocks) ? s.knock_count : kBenchMaxKnocks;
    for (uint32_t t = 0U; t <= s.end_ms; ++t) {
        if (t % 100U == 0U) {
            if (s.radar == BenchRadar::Continuous) {
                e.feedRadarReading(dynamicReading(t), t);
            } else if (s.radar == BenchRadar::SingleSuspect && t == 3000U) {
                e.feedRadarReading(staticReading(t), t);
            }
        }
        if (t % 10U == 0U) {
            int16_t az = 1000;
            for (size_t i = 0U; i < count; ++i) {
                if (s.knocks[i].jolt && !jolt_done[i] && t >= s.knocks[i].at_ms + 5U) {
                    jolt_done[i] = true;
                    az = 1120;
                }
                const uint32_t lift_at = s.knocks[i].at_ms + s.knocks[i].lift_ms;
                if (s.knocks[i].lift_ms != 0U && t >= lift_at && t < lift_at + 30U) {
                    az = ((t / 10U) % 2U == 0U) ? 1090 : 910;
                }
            }
            if (t >= s.handling_from_ms && t < s.handling_to_ms) {
                az = ((t / 10U) % 2U == 0U) ? 1300 : 700;
            }
            const int32_t delta = static_cast<int32_t>(az) - static_cast<int32_t>(prev_az);
            if (delta > 80 || delta < -80) {
                out.last_shake_ms = t;
            }
            prev_az = az;
            e.feedImuAccel(0, 0, az, t);
        }
        if (t > 0U && t % 32U == 0U) {
            uint16_t peak = 130U;
            bool clipped = false;
            for (size_t i = 0U; i < count; ++i) {
                if (s.knocks[i].at_ms > t - 32U && s.knocks[i].at_ms <= t) {
                    peak = s.knocks[i].peak;
                    clipped = s.knocks[i].clipped;
                }
            }
            e.feedPiezoWindow(peak, clipped, t);
        }
        AlertFrameV2 f{};
        const bool sent = e.poll(t, f);
        if (t < s.observe_from_ms) {
            continue;
        }
        if (out.moving_ms == 0U && e.imuState(t) == ImuState::Moving) {
            out.moving_ms = t;
        }
        if (sent) {
            const bool confirmed = f.tinyml_state == static_cast<uint8_t>(AlertState::Confirmed);
            const bool knock = f.tinyml_class == static_cast<uint8_t>(AlertClass::StructuralKnock);
            out.choc = out.choc || (f.flags & bs::core::kAlertFlagPiezoShock) != 0U;
            out.confirmed = out.confirmed || confirmed;
            out.knock_class = out.knock_class || knock;
            if (knock && confirmed && out.knock_confirmed_ms == 0U) {
                out.knock_confirmed_ms = t;
            }
        }
    }
    return out;
}

void test_engine_knock_own_jolt_counts(bs::test::SuiteContext& ctx) {
    // Le coup secoue aussi la Sonde (banc v2). Secousse vue avant la fermeture de la fenêtre
    // piézo (10 cas sur 12), puis après (fenêtre gagnante) : coup compté, CHOC, IMU stable.
    const BenchKnock before[1] = {{3205U, 600U, false, true, 0U}}; // secousse 3210, fenêtre 3232
    const BenchKnock after[1] = {{3230U, 600U, false, true, 0U}};  // fenêtre 3232, secousse 3240
    const BenchKnock* const cases[2] = {before, after};
    for (const BenchKnock* const knock : cases) {
        const BenchRun r = runBench({knock, 1U, BenchRadar::None, 0U, 0U, 3200U, 5000U});
        BS_TEST_CHECK(ctx, r.choc);
        BS_TEST_CHECK(ctx, r.moving_ms == 0U);
        BS_TEST_CHECK(ctx, r.knock_class && !r.confirmed); // frappe/Suspect : un seul coup
    }
    // Une fois mûr, ce même coup corrobore un radar Suspect.
    const BenchRun r = runBench({before, 1U, BenchRadar::SingleSuspect, 0U, 0U, 3200U, 5000U});
    BS_TEST_CHECK(ctx, r.moving_ms == 0U && r.confirmed);
}

void test_engine_double_knock_with_jolts_confirms(bs::test::SuiteContext& ctx) {
    // Double frappe qui secoue la Sonde, radar sur l'opérateur, espacée de 0,4 à 1,2 s :
    // frappe/CONFIRMED émise par la boucle normale à la maturation du second coup, sans
    // nouveau front piézo (fenêtres au repos après le coup).
    const bs::core::ProbeEngineConfig cfg{};
    const uint32_t gaps_ms[3] = {400U, 800U, 1200U};
    for (const uint32_t gap : gaps_ms) {
        const uint32_t second = 3205U + gap;
        const BenchKnock knocks[2] = {{3205U, 900U, false, true, 0U}, {second, 900U, false, true, 0U}};
        const BenchRun r = runBench({knocks, 2U, BenchRadar::Continuous, 0U, 0U, 3200U, 6000U});
        BS_TEST_CHECK(ctx, r.choc && r.moving_ms == 0U);
        BS_TEST_CHECK(ctx, r.knock_confirmed_ms >= second + cfg.knock_settle_ms);
        BS_TEST_CHECK(ctx, r.knock_confirmed_ms >= r.last_shake_ms + cfg.knock_settle_ms);
        BS_TEST_CHECK(ctx, r.knock_confirmed_ms <= second + 250U);
        BS_TEST_CHECK(ctx, (r.knock_confirmed_ms % 32U) != 0U); // hors fermeture de fenêtre
    }
}

void test_engine_shock_then_motion_never_confirms(bs::test::SuiteContext& ctx) {
    // Choc direct écrêté puis manipulation brusque : mouvement, jamais Confirmed.
    const BenchKnock clipped_shock[1] = {{3205U, 3000U, true, true, 0U}};
    BenchRun r = runBench({clipped_shock, 1U, BenchRadar::None, 3210U, 3700U, 3205U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3205U + 250U);
    BS_TEST_CHECK(ctx, !r.confirmed && !r.knock_class);
    // Choc franc qui corroborerait un radar Suspect s'il mûrissait : jamais Confirmed.
    const BenchKnock clean_shock[1] = {{3205U, 900U, false, true, 0U}};
    r = runBench({clean_shock, 1U, BenchRadar::SingleSuspect, 3210U, 3700U, 3205U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3205U + 250U);
    BS_TEST_CHECK(ctx, !r.confirmed);
    // Chute : secousses d'abord, impact écrêté 300 ms plus tard : rejeté (ni CHOC ni frappe).
    const BenchKnock impact[1] = {{3505U, 3000U, true, false, 0U}};
    r = runBench({impact, 1U, BenchRadar::None, 3200U, 3600U, 3200U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3200U + 60U);
    BS_TEST_CHECK(ctx, !r.choc && !r.confirmed && !r.knock_class);
}

void test_engine_table_knock_hands_lifted_corroborates(bs::test::SuiteContext& ctx) {
    // Banc v3 : coup sur la table, puis la main quitte la table 150 à 330 ms après (rafale
    // brève hors résonance). Pas un mouvement : le coup mûrit et corrobore le radar Suspect.
    const uint32_t lifts_ms[3] = {150U, 200U, 330U};
    for (const uint32_t lift : lifts_ms) {
        const BenchKnock knock[1] = {{3205U, 900U, false, true, lift}};
        const BenchRun r = runBench({knock, 1U, BenchRadar::SingleSuspect, 0U, 0U, 3200U, 5000U});
        BS_TEST_CHECK(ctx, r.choc && r.moving_ms == 0U && r.confirmed);
    }
    // Manipulation qui démarre juste après la résonance, avant que le coup soit mûr, et dure
    // plus de knock_burst_max_ms : mouvement, jamais Confirmed.
    const bs::core::ProbeEngineConfig cfg{};
    const BenchKnock knock[1] = {{3205U, 900U, false, true, 0U}};
    const BenchRun r = runBench({knock, 1U, BenchRadar::SingleSuspect, 3360U, 3860U, 3200U, 5000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && !r.confirmed);
    BS_TEST_CHECK(ctx, r.moving_ms <= 3360U + cfg.knock_burst_max_ms + cfg.knock_jolt_window_ms + 10U);
}

void test_engine_double_knock_hands_lifted_confirms(bs::test::SuiteContext& ctx) {
    // Banc v3 : double frappe sur la table, main levée après chaque coup (+250 ou +330 ms),
    // écarts de 0,4 à 1 s : frappe/CONFIRMED, sans « Sonde en mouvement » (0 sur 3 avant).
    const bs::core::ProbeEngineConfig cfg{};
    const uint32_t lifts_ms[2] = {250U, 330U};
    const uint32_t gaps_ms[3] = {400U, 600U, 1000U};
    for (const uint32_t lift : lifts_ms) {
        for (const uint32_t gap : gaps_ms) {
            const uint32_t second = 3205U + gap;
            const BenchKnock knocks[2] = {{3205U, 900U, false, true, lift},
                                          {second, 900U, false, true, lift}};
            const BenchRun r = runBench({knocks, 2U, BenchRadar::Continuous, 0U, 0U, 3200U, 6000U});
            BS_TEST_CHECK(ctx, r.choc && r.moving_ms == 0U);
            BS_TEST_CHECK(ctx, r.knock_confirmed_ms >= second + cfg.knock_settle_ms);
            BS_TEST_CHECK(ctx, r.knock_confirmed_ms <= second + 250U);
        }
    }
}

void test_engine_setdown_second_impact_never_confirms(bs::test::SuiteContext& ctx) {
    // Étape IMU, pire cas : Sonde reposée sans secousse préalable (impact compté), puis
    // lâchée (manipulation continue) pendant qu'un 2e impact franc survient à +160, +250
    // ou +350 ms. Il arrive pendant une rafale déjà en cours : pas un coup, jamais
    // frappe/CONFIRMED (le cas +160 ms confirmait avant la règle de fraîcheur).
    struct SetDown {
        uint32_t second_at_ms;
        uint32_t release_to_ms;
    };
    const SetDown cases[3] = {{3365U, 3465U}, {3455U, 3465U}, {3555U, 3565U}};
    for (const SetDown& c : cases) {
        const BenchKnock impacts[2] = {{3205U, 1500U, false, true, 0U},
                                       {c.second_at_ms, 700U, false, false, 0U}};
        const BenchRun r =
            runBench({impacts, 2U, BenchRadar::None, 3215U, c.release_to_ms, 3205U, 6000U});
        BS_TEST_CHECK(ctx, r.moving_ms != 0U);
        BS_TEST_CHECK(ctx, !r.confirmed && !r.knock_class);
    }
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
    bs::test::runTestCase(ctx, "engine_knock_own_jolt_counts", test_engine_knock_own_jolt_counts);
    bs::test::runTestCase(ctx, "engine_double_knock_with_jolts_confirms",
                          test_engine_double_knock_with_jolts_confirms);
    bs::test::runTestCase(ctx, "engine_shock_then_motion_never_confirms",
                          test_engine_shock_then_motion_never_confirms);
    bs::test::runTestCase(ctx, "engine_table_knock_hands_lifted_corroborates",
                          test_engine_table_knock_hands_lifted_corroborates);
    bs::test::runTestCase(ctx, "engine_double_knock_hands_lifted_confirms",
                          test_engine_double_knock_hands_lifted_confirms);
    bs::test::runTestCase(ctx, "engine_setdown_second_impact_never_confirms",
                          test_engine_setdown_second_impact_never_confirms);
    return ctx.failures;
}
