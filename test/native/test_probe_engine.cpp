#include <string.h>

#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "gyro_captures.h"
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

// Sonde posée et calme pendant `duration_ms` (pas de 10 ms).
void settleImu(ProbeEngine& e, uint32_t from_ms, uint32_t duration_ms) {
    for (uint32_t t = from_ms; t <= from_ms + duration_ms; t += 10U) {
        e.feedImuAccel(0, 0, 1000, t);
        e.feedImuGyro(0, 0, 0, t);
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
    settleImu(e, 0U, 700U);
    e.feedPiezoPeak(2000U, 700U);
    e.feedPiezoPeak(50U, 732U);
    settleImu(e, 710U, 1180U); // moins de 1,2 s : le coup est encore frais
    BS_TEST_CHECK(ctx, e.evaluate(1890U).state == AlertState::Idle);
    settleImu(e, 1900U, 50U); // Sonde toujours posée : il est mûr
    ProbeDecision d = e.evaluate(1950U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(1800U, 1950U);
    settleImu(e, 1960U, 1180U);
    d = e.evaluate(3140U); // second coup frais : le premier reste acquis
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    settleImu(e, 3150U, 50U);
    d = e.evaluate(3200U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(3200U, f));
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagPiezoShock) != 0U);
    BS_TEST_CHECK(ctx, f.piezo_shock == 2000U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagImuStable) != 0U);
    // L'alerte tient knock_window_ms après le dernier coup.
    BS_TEST_CHECK(ctx, e.evaluate(1950U + 3000U).state == AlertState::Confirmed);
    BS_TEST_CHECK(ctx, e.evaluate(1950U + 3001U).state == AlertState::Idle);
}

void test_engine_piezo_sustained_and_rebound_rejected(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 700U);
    e.feedPiezoPeak(2000U, 700U);
    e.feedPiezoPeak(2000U, 732U); // vibration soutenue : pas de front montant
    e.feedPiezoPeak(2000U, 764U);
    e.feedPiezoPeak(100U, 796U);
    e.feedPiezoPeak(2000U, 800U); // moins de 150 ms après : le même coup
    e.feedPiezoPeak(100U, 830U);
    settleImu(e, 710U, 1240U);
    BS_TEST_CHECK(ctx, e.evaluate(1950U).state == AlertState::Suspect); // un seul coup compté
    e.feedPiezoPeak(449U, 1950U); // sous le seuil
    settleImu(e, 1960U, 1240U);
    BS_TEST_CHECK(ctx, e.evaluate(3200U).state == AlertState::Suspect);

    // Second front bien plus faible, peu après le premier : un rebond, pas un double coup.
    struct Second {
        uint32_t gap_ms;
        uint16_t peak;
        AlertState state;
    };
    const Second seconds[5] = {{320U, 486U, AlertState::Suspect}, // rebond réel du 2026-12-25
                               {499U, 1299U, AlertState::Suspect},
                               {499U, 1300U, AlertState::Confirmed},
                               {500U, 450U, AlertState::Confirmed},
                               {160U, 2578U, AlertState::Confirmed}};
    for (const Second& second : seconds) {
        ProbeEngine k(1U);
        settleImu(k, 0U, 700U);
        k.feedPiezoPeak(2440U, 700U);
        k.feedPiezoPeak(2600U, 732U); // la crête d'un coup est sa plus forte fenêtre
        k.feedPiezoPeak(100U, 764U);
        settleImu(k, 710U, second.gap_ms - 10U);
        k.feedPiezoPeak(second.peak, 700U + second.gap_ms);
        k.feedPiezoPeak(100U, 732U + second.gap_ms);
        settleImu(k, 1210U, 1300U);
        BS_TEST_CHECK(ctx, k.evaluate(2510U).state == second.state);
    }
}

void test_engine_piezo_threshold_lmc6482(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    BS_TEST_CHECK(ctx, (bs::core::ProbeEngineConfig{}.piezo_threshold == 450U));
    settleImu(e, 0U, 1030U);
    // Bruit de fond mesuré derrière le LMC6482AIN (max 198) : jamais un coup.
    for (uint32_t t = 620U; t <= 1000U; t += 32U) {
        e.feedPiezoPeak((t & 64U) != 0U ? 198U : 108U, t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(1000U).state == AlertState::Idle);
    // Frappe légère pile au seuil puis seconde frappe : Confirmed (chacune une fois mûre).
    e.feedPiezoPeak(450U, 1032U);
    e.feedPiezoPeak(108U, 1064U);
    settleImu(e, 1040U, 1260U);
    ProbeDecision d = e.evaluate(2300U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);
    e.feedPiezoPeak(503U, 2300U);
    settleImu(e, 2310U, 1240U);
    d = e.evaluate(3550U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

void test_engine_imu_motion_freezes_radar_not_knocks(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    BS_TEST_CHECK(ctx, e.isImuStable(600U));
    e.feedImuAccel(500, 0, 1000, 610U); // secousse sans coup
    // En attente knock_jolt_window_ms : un front piézo pourrait encore l'expliquer.
    BS_TEST_CHECK(ctx, e.isImuStable(660U));
    BS_TEST_CHECK(ctx, !e.isImuStable(661U)); // inexpliquée : la Sonde bouge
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
    // La même secousse ne gêne pas un coup : le gyroscope sait que la Sonde est posée.
    ProbeEngine k(1U);
    settleImu(k, 0U, 600U);
    k.feedImuAccel(500, 0, 1000, 610U);
    settleImu(k, 620U, 80U);
    BS_TEST_CHECK(ctx, !k.isImuStable(700U));
    k.feedPiezoPeak(900U, 700U);
    settleImu(k, 710U, 1240U);
    BS_TEST_CHECK(ctx, k.evaluate(1950U).cls == AlertClass::StructuralKnock);
    // IMU muet -> non stable.
    BS_TEST_CHECK(ctx, !e.isImuStable(1330U + 1001U));
}

void test_engine_knock_corroborates_radar(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 700U);
    e.feedRadarReading(staticReading(700U), 700U);
    BS_TEST_CHECK(ctx, e.evaluate(700U).state == AlertState::Suspect);
    e.feedPiezoPeak(1500U, 710U);
    BS_TEST_CHECK(ctx, e.evaluate(710U).state == AlertState::Suspect); // coup frais
    settleImu(e, 710U, 1240U);
    const ProbeDecision d = e.evaluate(1950U);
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
    // Sans énergies de portes : repli sur l'état radar (PresentSimple -> Presence), au plus
    // un indice.
    const ProbeDecision d = e.evaluate(100U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::Presence && d.state == AlertState::Suspect);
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
// (32 ms, crête de repos 130), puis poll() à chaque milliseconde (cas du banc v2).
//
// Gyroscope : un coup fait vibrer la Sonde sur place (l'axe x s'inverse à chaque bloc de
// 50 ms, l'angle reste nul), une main la fait tourner. Amplitudes tirées des captures IMU du
// 2026-12-24 ; celle d'un coup suit sa crête piézo (valeurs pour 1000).
// ---------------------------------------------------------------------------
constexpr int32_t kGyroImpact = 236;   // coup : 3,6 °/s pendant 100 ms
constexpr int32_t kGyroRing = 46;      // puis 0,7 °/s jusqu'à 500 ms
constexpr int16_t kGyroHeldStill = 46; // tenue immobile : 0,7 °/s
constexpr int32_t kGyroTurn = 1310;    // main : 10 °/s

/// Rotation d'une main : de 0 à 10 °/s en 250 ms, puis elle s'inverse deux fois par seconde.
/// 1° est dépassé en 0,22 s, comme le plus vif des levers réels.
int16_t turnRate(uint32_t since_ms) {
    const int32_t phase = static_cast<int32_t>((since_ms + 250U) % 1000U);
    const int32_t ramp = (phase < 500) ? phase - 250 : 750 - phase; // de -250 à 250
    return static_cast<int16_t>(ramp * kGyroTurn / 250);
}

enum class BenchRadar : uint8_t { None, Continuous, SingleSuspect };

struct BenchKnock {
    uint32_t at_ms;
    uint16_t peak;
    uint32_t shake_ms; // le coup secoue la Sonde : 120 mg par échantillon dès coup + 5 ms (DLPF)
};
constexpr uint32_t kOneJolt = 10U;

struct BenchScenario {
    const BenchKnock* knocks;
    size_t knock_count;
    BenchRadar radar;          // Continuous : opérateur vu ; SingleSuspect : 1 lecture à 3 s
    uint32_t handling_from_ms; // manipulation continue (±300 mg) sur [from, to)
    uint32_t handling_to_ms;
    uint32_t observe_from_ms;  // trames et état IMU analysés à partir d'ici
    uint32_t end_ms;
    uint32_t held_from_ms = 0U; // Sonde soulevée en 0,5 s, puis tenue immobile, sur [from, to)
    uint32_t held_to_ms = 0U;
};

struct BenchRun {
    uint32_t knock_confirmed_ms = 0U; // 1re trame frappe/CONFIRMED (0 = jamais)
    bool confirmed = false;           // une trame CONFIRMED, toute classe
    bool knock_class = false;         // une trame de classe frappe
    uint32_t moving_ms = 0U;          // 1er instant « Sonde en mouvement » (0 = jamais)
    uint32_t last_shake_ms = 0U;      // dernier échantillon IMU au-dessus de 80 mg
    bool choc = false;                // bit CHOC vu
    uint32_t unconfirmed_ms = 0U;     // temps passé hors frappe/CONFIRMED après la 1re
};

BenchRun runBench(const BenchScenario& s) {
    ProbeEngine e(1U);
    BenchRun out{};
    int16_t prev_az = 1000;
    const size_t count = s.knock_count;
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
            int16_t gx = 0;
            int16_t turn = 0;
            for (size_t i = 0U; i < count; ++i) {
                const uint32_t start = s.knocks[i].at_ms + 5U;
                if (t >= start && t < start + s.knocks[i].shake_ms) {
                    az = (((t - start) / 10U) % 2U == 0U) ? 1120 : 1000;
                }
                if (t >= start && t < start + 500U) {
                    const int32_t per_1000 = (t < start + 100U) ? kGyroImpact : kGyroRing;
                    const int16_t lsb = static_cast<int16_t>(per_1000 * s.knocks[i].peak / 1000);
                    gx = (lsb > gx) ? lsb : gx;
                }
            }
            if (t >= s.held_from_ms && t < s.held_to_ms) {
                turn = (t < s.held_from_ms + 500U) ? turnRate(t - s.held_from_ms) : int16_t{0};
                gx = (gx < kGyroHeldStill) ? kGyroHeldStill : gx;
            }
            if (t >= s.handling_from_ms && t < s.handling_to_ms) {
                az = ((t / 10U) % 2U == 0U) ? 1300 : 700;
                turn = turnRate(t - s.handling_from_ms);
            }
            const int32_t delta = static_cast<int32_t>(az) - static_cast<int32_t>(prev_az);
            if (delta > 80 || delta < -80) {
                out.last_shake_ms = t;
            }
            prev_az = az;
            e.feedImuAccel(0, 0, az, t);
            const int32_t swing = ((t / 50U) % 2U == 0U) ? gx : -gx;
            e.feedImuGyro(static_cast<int16_t>(turn + swing), 0, 0, t);
        }
        if (t > 0U && t % 32U == 0U) {
            uint16_t peak = 130U;
            for (size_t i = 0U; i < count; ++i) {
                if (s.knocks[i].at_ms > t - 32U && s.knocks[i].at_ms <= t) {
                    peak = s.knocks[i].peak;
                }
            }
            e.feedPiezoPeak(peak, t);
        }
        AlertFrameV2 f{};
        const bool sent = e.poll(t, f);
        if (t < s.observe_from_ms) {
            continue;
        }
        if (out.moving_ms == 0U && e.imuState(t) == ImuState::Moving) {
            out.moving_ms = t;
        }
        const ProbeDecision d = e.evaluate(t);
        if (out.knock_confirmed_ms != 0U &&
            (d.cls != AlertClass::StructuralKnock || d.state != AlertState::Confirmed)) {
            ++out.unconfirmed_ms;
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
    const BenchKnock before[1] = {{3205U, 600U, kOneJolt}}; // secousse 3210, fenêtre 3232
    const BenchKnock after[1] = {{3230U, 600U, kOneJolt}};  // fenêtre 3232, secousse 3240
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
    // Double frappe qui secoue la Sonde, radar sur l'opérateur, espacée de 0,2 à 2,9 s :
    // frappe/CONFIRMED émise par la boucle normale 1,2 s après le second coup, sans nouveau
    // front piézo.
    const uint32_t gaps_ms[5] = {200U, 400U, 800U, 1200U, 2900U};
    for (const uint32_t gap : gaps_ms) {
        const uint32_t second = 3205U + gap;
        const BenchKnock knocks[2] = {{3205U, 900U, kOneJolt}, {second, 900U, kOneJolt}};
        const BenchRun r =
            runBench({knocks, 2U, BenchRadar::Continuous, 0U, 0U, 3200U, second + 2000U});
        BS_TEST_CHECK(ctx, r.choc && r.moving_ms == 0U);
        BS_TEST_CHECK(ctx, r.knock_confirmed_ms >= second + 1200U);
        BS_TEST_CHECK(ctx, r.knock_confirmed_ms <= second + 1300U);
    }
}

void test_engine_shaking_never_erases_a_knock(bs::test::SuiteContext& ctx) {
    // Un coup fort secoue la Sonde jusqu'à 1 s (capture doubles_coups). Aucun mouvement, les
    // deux coups comptent.
    const BenchKnock strong[2] = {{3205U, 900U, 1000U}, {5205U, 900U, 1000U}};
    BenchRun r = runBench({strong, 2U, BenchRadar::None, 0U, 0U, 3200U, 7000U});
    BS_TEST_CHECK(ctx, r.moving_ms == 0U && r.knock_confirmed_ms != 0U);
    // Une frappe trop faible pour le piézo secoue aussi la Sonde : elle gèle le radar, mais
    // n'efface pas le coup précédent et ne bloque pas le suivant.
    const BenchKnock mixed[3] = {
        {3205U, 900U, 300U}, {4705U, 300U, 300U}, {5305U, 900U, 300U}};
    r = runBench({mixed, 3U, BenchRadar::None, 0U, 0U, 3200U, 7000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U);
    BS_TEST_CHECK(ctx, r.knock_confirmed_ms != 0U && r.knock_confirmed_ms <= 5305U + 1300U);
}

void test_engine_knock_window_slides(bs::test::SuiteContext& ctx) {
    // Un coup par seconde : confirmé dès le deuxième, puis sans interruption jusqu'à 3 s
    // après le dernier. Aucun coup n'est perdu à l'expiration du premier.
    constexpr size_t kCount = 9U;
    BenchKnock regular[kCount]{};
    for (size_t i = 0U; i < kCount; ++i) {
        regular[i] = {3205U + static_cast<uint32_t>(i) * 1000U, 900U, kOneJolt};
    }
    const uint32_t last = regular[kCount - 1U].at_ms;
    BenchRun r = runBench({regular, kCount, BenchRadar::None, 0U, 0U, 3200U, last + 3000U});
    BS_TEST_CHECK(ctx, r.knock_confirmed_ms != 0U && r.knock_confirmed_ms <= 4205U + 1300U);
    BS_TEST_CHECK(ctx, r.unconfirmed_ms == 0U);
    r = runBench({regular, kCount, BenchRadar::None, 0U, 0U, 3200U, last + 3100U});
    BS_TEST_CHECK(ctx, r.unconfirmed_ms > 0U); // puis l'alerte retombe
    // Seul le coup trop ancien sort : le deuxième et le troisième suffisent.
    const BenchKnock late[3] = {{3205U, 900U, 0U}, {6305U, 900U, 0U}, {7205U, 900U, 0U}};
    r = runBench({late, 3U, BenchRadar::None, 0U, 0U, 3200U, 9000U});
    BS_TEST_CHECK(ctx, r.knock_confirmed_ms > 7205U);
    // Des coups à plus de 3 s l'un de l'autre ne se confirment jamais.
    const BenchKnock apart[3] = {{3205U, 900U, 0U}, {6305U, 900U, 0U}, {9405U, 900U, 0U}};
    r = runBench({apart, 3U, BenchRadar::None, 0U, 0U, 3200U, 13000U});
    BS_TEST_CHECK(ctx, r.knock_class && !r.confirmed);
}

void test_engine_fast_knocks_confirm_while_they_last(bs::test::SuiteContext& ctx) {
    // 4 coups par seconde pendant 5 s : la Sonde vibre sans arrêt, le calme ne revient jamais.
    // Ce n'est pas une prise en main, et l'alerte n'attend pas la fin de la série.
    constexpr size_t kCount = 20U;
    BenchKnock burst[kCount]{};
    for (size_t i = 0U; i < kCount; ++i) {
        burst[i] = {3205U + static_cast<uint32_t>(i) * 250U, 900U, 250U};
    }
    const BenchRun r = runBench({burst, kCount, BenchRadar::None, 0U, 0U, 3200U, 8000U});
    BS_TEST_CHECK(ctx, r.moving_ms == 0U);
    BS_TEST_CHECK(ctx, r.knock_confirmed_ms != 0U && r.knock_confirmed_ms <= 3205U + 1600U);
    BS_TEST_CHECK(ctx, r.unconfirmed_ms == 0U);
}

void test_engine_waiting_knocks_are_bounded(bs::test::SuiteContext& ctx) {
    // Gyroscope figé : rien ne prouve le calme, aucun coup ne mûrit. La file d'attente reste
    // bornée et les coups les plus récents comptent dès que la mesure reprend.
    ProbeEngine e(1U);
    settleImu(e, 0U, 700U);
    uint32_t t = 710U;
    for (uint32_t i = 0U; i < 100U; ++i, t += 200U) {
        e.feedPiezoPeak(900U, t);
        e.feedPiezoPeak(100U, t + 32U);
        e.feedImuAccel(0, 0, 1000, t);
        BS_TEST_CHECK(ctx, e.evaluate(t).state == AlertState::Idle);
    }
    settleImu(e, t, 300U);
    const ProbeDecision d = e.evaluate(t + 300U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

void test_engine_in_hand_ignores_piezo_only(bs::test::SuiteContext& ctx) {
    // Tenue immobile de 3 à 8 s, deux contacts des doigts, puis Sonde reposée et deux coups.
    const BenchKnock knocks[4] = {{5205U, 1400U, 0U},
                                  {5905U, 1100U, 0U},
                                  {9605U, 900U, kOneJolt},
                                  {10205U, 900U, kOneJolt}};
    // En main : ni frappe ni CHOC, IMU affichée « en mouvement », mais le radar vote toujours.
    BenchRun r = runBench({knocks, 4U, BenchRadar::Continuous, 0U, 0U, 4000U, 8000U, 3000U, 8000U});
    BS_TEST_CHECK(ctx, r.moving_ms == 4000U);
    BS_TEST_CHECK(ctx, !r.choc && !r.knock_class && r.confirmed);
    // Reposée : une seconde de calme rend la main au piézo.
    r = runBench({knocks, 4U, BenchRadar::None, 0U, 0U, 9100U, 12000U, 3000U, 8000U});
    BS_TEST_CHECK(ctx, r.moving_ms == 0U && r.choc);
    BS_TEST_CHECK(ctx, r.knock_confirmed_ms != 0U && r.knock_confirmed_ms <= 10205U + 1300U);
}

// Rejoue un bloc réel (50 ms) à partir de `t`, accéléromètre immobile ; rend l'instant suivant.
uint32_t playBlock(ProbeEngine& e, const bs::test::GyroBlock& b, uint32_t t) {
    for (uint32_t i = 0U; i < bs::test::kBlockSamples; ++i, t += 10U) {
        e.feedImuAccel(0, 0, 1000, t);
        e.feedImuGyro(bs::test::blockSample(b.x, i), bs::test::blockSample(b.y, i),
                      bs::test::blockSample(b.z, i), t);
    }
    return t;
}

struct CaptureRun {
    uint32_t suspect_ms = 0U;   // premier indice, depuis le début de l'extrait (0 = jamais)
    uint32_t confirmed_ms = 0U; // première confirmation (0 = jamais)
    ImuState imu = ImuState::Unavailable; // à la fin
};

/// Rejoue un extrait réel, Sonde posée au départ : gyroscope à 100 Hz et crête piézo toutes les
/// 32 ms, puis `calm_ms` de calme parfait.
CaptureRun playCapture(const bs::test::GyroBlock* blocks, size_t block_count,
                       const uint16_t* peaks, size_t peak_count, uint32_t calm_ms) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 1040U);
    constexpr uint32_t kStart = 1050U;
    CaptureRun out{};
    const uint32_t blocks_ms = static_cast<uint32_t>(block_count) * 50U;
    for (uint32_t ms = 0U; ms < blocks_ms + calm_ms; ++ms) {
        const uint32_t t = kStart + ms;
        if (ms % 10U == 0U) {
            const uint32_t i = (ms / 10U) % bs::test::kBlockSamples;
            const bs::test::GyroBlock b =
                (ms < blocks_ms) ? blocks[ms / 50U] : bs::test::GyroBlock{0, 0, 0};
            e.feedImuAccel(0, 0, 1000, t);
            e.feedImuGyro(bs::test::blockSample(b.x, i), bs::test::blockSample(b.y, i),
                          bs::test::blockSample(b.z, i), t);
        }
        if (ms > 0U && ms % 32U == 0U) {
            const size_t window = ms / 32U - 1U;
            e.feedPiezoPeak((window < peak_count) ? peaks[window] : uint16_t{100U}, t);
        }
        const AlertState state = e.evaluate(t).state;
        if (state == AlertState::Suspect && out.suspect_ms == 0U) {
            out.suspect_ms = ms;
        }
        if (state == AlertState::Confirmed && out.confirmed_ms == 0U) {
            out.confirmed_ms = ms;
        }
        out.imu = e.imuState(t);
    }
    return out;
}

void test_engine_real_strong_double_knock_confirms(bs::test::SuiteContext& ctx) {
    // Double coup naturel du 2026-12-25, écrêté, que l'ancienne règle prenait pour une prise en
    // main. Premier front à 128 ms, second à 608 ms : confirmé 1,2 s après le second.
    using bs::test::kStrongDoubleKnock;
    using bs::test::kStrongDoubleKnockPiezo;
    CaptureRun r = playCapture(kStrongDoubleKnock, 48U, kStrongDoubleKnockPiezo, 75U, 0U);
    BS_TEST_CHECK(ctx, r.suspect_ms >= 1328U && r.suspect_ms <= 1378U);
    BS_TEST_CHECK(ctx, r.confirmed_ms >= 1808U && r.confirmed_ms <= 1858U);
    BS_TEST_CHECK(ctx, r.imu == ImuState::Stable);
    // Le même premier coup, seul : son rebond, 320 ms plus tard, n'en fait pas un double.
    r = playCapture(kStrongDoubleKnock, 12U, kStrongDoubleKnockPiezo, 18U, 4000U);
    BS_TEST_CHECK(ctx, r.suspect_ms != 0U && r.confirmed_ms == 0U);
}

void test_engine_real_pick_up_contacts_never_count(bs::test::SuiteContext& ctx) {
    // Prise en main réelle : neuf fronts piézo, le premier 0,5 s avant que la Sonde ne quitte la
    // table. Aucun n'est annoncé.
    const CaptureRun r = playCapture(bs::test::kPickUpWithContacts, 26U,
                                     bs::test::kPickUpWithContactsPiezo, 41U, 3000U);
    BS_TEST_CHECK(ctx, r.suspect_ms == 0U && r.confirmed_ms == 0U);
}

void test_engine_elbows_on_table_contacts_ignored(bs::test::SuiteContext& ctx) {
    // Captures réelles : lever, puis coudes posés. Un contact des doigts toutes les 300 ms ne
    // devient jamais une frappe, même quand la rotation repasse sous 0,2 °/s.
    ProbeEngine e(1U);
    settleImu(e, 0U, 1040U);
    uint32_t t = 1050U;
    for (const bs::test::GyroBlock& b : bs::test::kSlowPickUp) {
        t = playBlock(e, b, t);
    }
    size_t i = 0U;
    for (const bs::test::GyroBlock& b : bs::test::kElbowsOnTable) {
        t = playBlock(e, b, t);
        BS_TEST_CHECK(ctx, e.imuState(t) == ImuState::Moving);
        e.feedPiezoPeak((++i % 6U == 0U) ? 1400U : 100U, t);
        BS_TEST_CHECK(ctx, e.evaluate(t).state == AlertState::Idle);
    }
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(t, f));
    constexpr uint8_t kShockOrStable =
        bs::core::kAlertFlagPiezoShock | bs::core::kAlertFlagImuStable;
    BS_TEST_CHECK(ctx, (f.flags & kShockOrStable) == 0U);
    // Le radar, lui, vote toujours en main.
    for (uint32_t k = 0U; k < 3U; ++k) {
        e.feedRadarReading(dynamicReading(t), t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(t).state == AlertState::Confirmed);
}

void test_engine_slow_pick_up_after_shock_never_confirms(bs::test::SuiteContext& ctx) {
    // Lever réel : la Sonde est saisie (choc), reste calme 150 ms, puis se soulève. Le choc ne
    // mûrit jamais et ne corrobore donc pas le radar.
    ProbeEngine e(1U);
    settleImu(e, 0U, 1040U);
    e.feedRadarReading(staticReading(1040U), 1040U);
    uint32_t t = 1050U;
    e.feedPiezoPeak(900U, t);
    e.feedPiezoPeak(100U, t);
    for (const bs::test::GyroBlock& b : bs::test::kSlowPickUp) {
        t = playBlock(e, b, t);
        const ProbeDecision d = e.evaluate(t);
        BS_TEST_CHECK(ctx, d.state == AlertState::Suspect && d.cls == AlertClass::VitalSign);
    }
    BS_TEST_CHECK(ctx, e.imuState(t) == ImuState::Moving);

    // Lever plus lent encore (1,5 °/s), 0,6 s après le choc : le verdict « en main » tombe plus
    // de 1,2 s après lui, mais le doute l'a empêché de mûrir.
    ProbeEngine slow(1U);
    settleImu(slow, 0U, 1040U);
    t = 1050U;
    slow.feedPiezoPeak(900U, t);
    slow.feedPiezoPeak(100U, t);
    for (int32_t i = 0; i < 40; ++i) {
        const int32_t turn = (i < 12) ? 0 : 983 + ((i % 2 == 0) ? 66 : -66);
        t = playBlock(slow, {0, static_cast<int16_t>(turn), 0}, t);
        BS_TEST_CHECK(ctx, slow.evaluate(t).state == AlertState::Idle);
        BS_TEST_CHECK(ctx, i != 24 || slow.imuState(t) == ImuState::Stable); // 1,25 s après
    }
    BS_TEST_CHECK(ctx, slow.imuState(t) == ImuState::Moving);
}

void test_engine_rattling_pick_up_never_confirms(bs::test::SuiteContext& ctx) {
    // Prise en main avec un choc toutes les 160 ms : aucun n'est annoncé, ni avant ni après le
    // verdict « en main ».
    constexpr size_t kCount = 20U;
    BenchKnock contacts[kCount]{};
    for (size_t i = 0U; i < kCount; ++i) {
        contacts[i] = {3205U + static_cast<uint32_t>(i) * 160U, 900U, 0U};
    }
    const BenchRun r = runBench({contacts, kCount, BenchRadar::None, 3210U, 7000U, 3200U, 9000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U);
    BS_TEST_CHECK(ctx, !r.confirmed && !r.knock_class);
}

void test_engine_shock_then_motion_never_confirms(bs::test::SuiteContext& ctx) {
    // Choc direct puis manipulation brusque : mouvement, jamais Confirmed.
    const BenchKnock strong_shock[1] = {{3205U, 3000U, kOneJolt}};
    BenchRun r = runBench({strong_shock, 1U, BenchRadar::None, 3210U, 3700U, 3205U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3205U + 300U);
    BS_TEST_CHECK(ctx, !r.confirmed && !r.knock_class);
    // Le même choc corroborerait un radar Suspect s'il mûrissait : jamais Confirmed.
    r = runBench({strong_shock, 1U, BenchRadar::SingleSuspect, 3210U, 3700U, 3205U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3205U + 300U);
    BS_TEST_CHECK(ctx, !r.confirmed);
    // Chute : secousses d'abord, impact 300 ms plus tard : rejeté (ni CHOC ni frappe).
    const BenchKnock impact[1] = {{3505U, 3000U, 0U}};
    r = runBench({impact, 1U, BenchRadar::None, 3200U, 3600U, 3200U, 6000U});
    BS_TEST_CHECK(ctx, r.moving_ms != 0U && r.moving_ms <= 3200U + 60U);
    BS_TEST_CHECK(ctx, !r.choc && !r.confirmed && !r.knock_class);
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
    bs::test::runTestCase(ctx, "engine_imu_motion_freezes_radar_not_knocks",
                          test_engine_imu_motion_freezes_radar_not_knocks);
    bs::test::runTestCase(ctx, "engine_knock_corroborates_radar", test_engine_knock_corroborates_radar);
    bs::test::runTestCase(ctx, "engine_ble_count_and_ascii_bytes", test_engine_ble_count_and_ascii_bytes);
    bs::test::runTestCase(ctx, "engine_reset_keeps_identity", test_engine_reset_keeps_identity);
    bs::test::runTestCase(ctx, "engine_knock_own_jolt_counts", test_engine_knock_own_jolt_counts);
    bs::test::runTestCase(ctx, "engine_double_knock_with_jolts_confirms",
                          test_engine_double_knock_with_jolts_confirms);
    bs::test::runTestCase(ctx, "engine_shaking_never_erases_a_knock",
                          test_engine_shaking_never_erases_a_knock);
    bs::test::runTestCase(ctx, "engine_knock_window_slides", test_engine_knock_window_slides);
    bs::test::runTestCase(ctx, "engine_fast_knocks_confirm_while_they_last",
                          test_engine_fast_knocks_confirm_while_they_last);
    bs::test::runTestCase(ctx, "engine_waiting_knocks_are_bounded",
                          test_engine_waiting_knocks_are_bounded);
    bs::test::runTestCase(ctx, "engine_in_hand_ignores_piezo_only",
                          test_engine_in_hand_ignores_piezo_only);
    bs::test::runTestCase(ctx, "engine_real_strong_double_knock_confirms",
                          test_engine_real_strong_double_knock_confirms);
    bs::test::runTestCase(ctx, "engine_real_pick_up_contacts_never_count",
                          test_engine_real_pick_up_contacts_never_count);
    bs::test::runTestCase(ctx, "engine_elbows_on_table_contacts_ignored",
                          test_engine_elbows_on_table_contacts_ignored);
    bs::test::runTestCase(ctx, "engine_slow_pick_up_after_shock_never_confirms",
                          test_engine_slow_pick_up_after_shock_never_confirms);
    bs::test::runTestCase(ctx, "engine_rattling_pick_up_never_confirms",
                          test_engine_rattling_pick_up_never_confirms);
    bs::test::runTestCase(ctx, "engine_shock_then_motion_never_confirms",
                          test_engine_shock_then_motion_never_confirms);
    return ctx.failures;
}
