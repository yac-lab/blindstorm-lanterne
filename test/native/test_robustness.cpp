// Régressions P0/P1 de l'audit firmware (Équipe Lanterne).
#include <string.h>

#include "core/alert_frame.h"
#include "core/hand_detector.h"
#include "core/ld2420_bootstrap.h"
#include "core/ld2420_parser.h"
#include "core/probe_engine.h"
#include "test_harness.h"

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameType;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::ImuFreezeWatch;
using bs::core::ImuState;
using bs::core::Ld2420Bootstrap;
using bs::core::Ld2420Parser;
using bs::core::ProbeDecision;
using bs::core::ProbeEngine;
using bs::core::RadarLink;
using bs::core::RadarReading;
using bs::core::RadarTargetState;

RadarReading dynamicReading(uint32_t ts) {
    RadarReading r{};
    r.timestamp_ms = ts;
    r.distance_cm = 90U;
    r.state = RadarTargetState::Moving;
    r.has_gate_energies = true;
    r.gate_energies = {11773, 18845, 35730, 1429, 481, 130, 205, 81, 29, 29, 26, 20, 18, 13, 17, 13};
    return r;
}

void settleImu(ProbeEngine& e, uint32_t from_ms, uint32_t duration_ms) {
    for (uint32_t t = from_ms; t <= from_ms + duration_ms; t += 10U) {
        e.feedImuAccel(0, 0, 1000, t);
        e.feedImuGyro(0, 0, 0, t);
    }
}

size_t feedText(ProbeEngine& e, const char* text, uint32_t now_ms) {
    return e.feedRadarBytes(reinterpret_cast<const uint8_t*>(text), strlen(text), now_ms);
}

// Trame binaire LD2420 mode énergie (45 octets) : état, distance, 16 énergies.
size_t energyFrame(uint8_t state, uint16_t dist_cm, uint16_t energy, uint8_t* out) {
    size_t p = 0U;
    const uint8_t hdr[4] = {0xF4U, 0xF3U, 0xF2U, 0xF1U};
    for (uint8_t b : hdr) {
        out[p++] = b;
    }
    out[p++] = 35U;
    out[p++] = 0U;
    out[p++] = state;
    out[p++] = static_cast<uint8_t>(dist_cm & 0xFFU);
    out[p++] = static_cast<uint8_t>(dist_cm >> 8U);
    for (int g = 0; g < 16; ++g) {
        out[p++] = static_cast<uint8_t>(energy & 0xFFU);
        out[p++] = static_cast<uint8_t>(energy >> 8U);
    }
    const uint8_t tail[4] = {0xF8U, 0xF7U, 0xF6U, 0xF5U};
    for (uint8_t b : tail) {
        out[p++] = b;
    }
    return p;
}

// ACK LD2420 : FD FC FB FA | len | (cmd | 0x0100) | statut | 04 03 02 01.
size_t ackFrame(uint16_t cmd, uint16_t status, uint8_t* out) {
    const uint8_t payload[4] = {static_cast<uint8_t>((cmd | 0x0100U) & 0xFFU),
                                static_cast<uint8_t>((cmd | 0x0100U) >> 8U),
                                static_cast<uint8_t>(status & 0xFFU),
                                static_cast<uint8_t>(status >> 8U)};
    size_t p = 0U;
    const uint8_t hdr[4] = {0xFDU, 0xFCU, 0xFBU, 0xFAU};
    for (uint8_t b : hdr) {
        out[p++] = b;
    }
    out[p++] = 4U;
    out[p++] = 0U;
    for (uint8_t b : payload) {
        out[p++] = b;
    }
    const uint8_t tail[4] = {0x04U, 0x03U, 0x02U, 0x01U};
    for (uint8_t b : tail) {
        out[p++] = b;
    }
    return p;
}

uint16_t cmdWord(const uint8_t* frame) {
    return static_cast<uint16_t>(frame[6] | (frame[7] << 8U));
}

// --- P0 #4 : absence explicite avant TinyML, distance indisponible = 0xFFFF ---
void test_absence_frames_never_alert(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    uint8_t buf[64];
    for (uint32_t i = 0U; i < 3U; ++i) {
        const size_t n = energyFrame(0x00U, 0U, 0U, buf); // énergies nulles, distance 0
        BS_TEST_CHECK(ctx, e.feedRadarBytes(buf, n, 100U + i * 100U) == 1U);
    }
    const ProbeDecision d = e.evaluate(300U);
    BS_TEST_CHECK(ctx, d.state == AlertState::Idle && d.cls == AlertClass::None);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(300U, f));
    BS_TEST_CHECK(ctx, f.type == static_cast<uint8_t>(AlertFrameType::Heartbeat));
    BS_TEST_CHECK(ctx, f.dist_cm == bs::core::kAlertDistUnknown);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagRadarLost) == 0U);
    BS_TEST_CHECK(ctx, f.radar_state == 0U);
}

void test_ascii_on_without_range_has_unknown_distance(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    BS_TEST_CHECK(ctx, feedText(e, "ON\r\n", 100U) == 1U);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(100U, f));
    BS_TEST_CHECK(ctx, f.dist_cm == bs::core::kAlertDistUnknown);
    BS_TEST_CHECK(ctx, feedText(e, "Range 140\r\n", 150U) == 0U);
    BS_TEST_CHECK(ctx, feedText(e, "OFF\r\n", 200U) == 1U);
    BS_TEST_CHECK(ctx, e.poll(2200U, f));
    BS_TEST_CHECK(ctx, f.dist_cm == bs::core::kAlertDistUnknown);
}

// --- P1 : une seule observation par cycle ASCII ---
void test_ascii_cycle_counts_once(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    BS_TEST_CHECK(ctx, feedText(e, "ON\r\nRange 120\r\nON\r\nRange 120\r\n", 100U) == 2U);
    BS_TEST_CHECK(ctx, e.evaluate(100U).state == AlertState::Suspect); // 2 votes, pas 4
    BS_TEST_CHECK(ctx, feedText(e, "ON\r\nRange 118\r\n", 200U) == 1U);
    BS_TEST_CHECK(ctx, e.evaluate(200U).state == AlertState::Confirmed);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(200U, f));
    BS_TEST_CHECK(ctx, f.dist_cm == 118U);

    ProbeEngine r(1U); // « Range » seul : distance uniquement, aucun vote
    BS_TEST_CHECK(ctx, feedText(r, "Range 90\r\nRange 90\r\nRange 90\r\n", 100U) == 0U);
    BS_TEST_CHECK(ctx, r.evaluate(100U).state == AlertState::Idle);
    BS_TEST_CHECK(ctx, !r.isRadarLost(100U));
}

// --- P0 #5 : IMU en mouvement invalide Confirmed ---
void test_imu_motion_invalidates_confirmed(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 600U);
    for (uint32_t t = 700U; t <= 800U; t += 50U) {
        e.feedRadarReading(dynamicReading(t), t);
    }
    BS_TEST_CHECK(ctx, e.evaluate(800U).state == AlertState::Confirmed);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(800U, f));
    BS_TEST_CHECK(ctx, f.tinyml_state == static_cast<uint8_t>(AlertState::Confirmed));

    e.feedImuAccel(600, 0, 1000, 810U); // secousse
    e.feedRadarReading(dynamicReading(820U), 820U); // ignorée : secousse pas encore tranchée
    // Aucun front piézo dans knock_jolt_window_ms (50 ms) : c'est un mouvement.
    BS_TEST_CHECK(ctx, e.imuState(861U) == ImuState::Moving);
    BS_TEST_CHECK(ctx, e.evaluate(861U).state == AlertState::Idle);
    BS_TEST_CHECK(ctx, e.poll(2810U, f) && f.tinyml_state == static_cast<uint8_t>(AlertState::Idle));
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagImuStable) == 0U);

    // Retour au calme sans nouvelle lecture : l'ancienne alerte ne revient pas.
    settleImu(e, 820U, 700U);
    BS_TEST_CHECK(ctx, e.imuState(1520U) == ImuState::Stable);
    BS_TEST_CHECK(ctx, e.evaluate(1520U).state == AlertState::Idle);
    e.feedRadarReading(dynamicReading(1530U), 1530U);
    BS_TEST_CHECK(ctx, e.evaluate(1530U).state == AlertState::Suspect);
}

// --- P0 #5 : IMU muet -> radar dégradé ; reprise -> période de calme ---
void test_imu_mute_degraded_then_calm_after_resume(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    BS_TEST_CHECK(ctx, e.imuState(0U) == ImuState::Unavailable);
    settleImu(e, 0U, 600U);
    BS_TEST_CHECK(ctx, e.imuState(600U) == ImuState::Stable);
    BS_TEST_CHECK(ctx, e.imuState(1601U) == ImuState::Unavailable); // muet > 1 s

    for (uint32_t t = 1700U; t <= 1800U; t += 50U) {
        e.feedRadarReading(dynamicReading(t), t); // mode radar dégradé : votes acceptés
    }
    e.feedPiezoPeak(2000U, 1810U); // piézo ignoré sans IMU
    e.feedPiezoPeak(0U, 1900U);
    e.feedPiezoPeak(2000U, 2000U);
    const ProbeDecision d = e.evaluate(2000U);
    BS_TEST_CHECK(ctx, d.state == AlertState::Confirmed && d.cls == AlertClass::Presence);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, e.poll(2000U, f) && (f.flags & bs::core::kAlertFlagPiezoShock) == 0U);

    e.feedImuAccel(0, 0, 1000, 2100U); // reprise : calme imposé, votes effacés
    BS_TEST_CHECK(ctx, e.imuState(2100U) == ImuState::Moving);
    BS_TEST_CHECK(ctx, e.evaluate(2100U).state == AlertState::Idle);
    e.feedPiezoPeak(0U, 2100U);
    e.feedPiezoPeak(2000U, 2105U); // la Sonde est peut-être en main : coup ignoré
    settleImu(e, 2110U, 600U);
    BS_TEST_CHECK(ctx, e.imuState(2710U) == ImuState::Stable);
    BS_TEST_CHECK(ctx, e.evaluate(2710U).state == AlertState::Idle);
    e.feedRadarReading(dynamicReading(2720U), 2720U);
    BS_TEST_CHECK(ctx, e.evaluate(2720U).state == AlertState::Suspect);
}

// --- IMU figée (essai au banc du 2026-12-24 : « stable » pendant trois levers) ---

enum class Mpu : uint8_t { AtRest, Handled, Asleep, Stuck };

// MPU-6050 simulé, lu avec les règles de hal_imu.cpp et de serviceImu() : un relevé vivant
// va au moteur, un relevé répété non ; un capteur figé est déclaré perdu, puis relancé 1 s
// plus tard. Le radar voit l'opérateur en permanence.
struct ImuRig {
    ProbeEngine e{1U};
    ImuFreezeWatch watch;
    Mpu mpu = Mpu::AtRest;
    uint32_t now_ms = 0U;
    uint32_t retry_ms = 0U;
    uint32_t losses = 0U;
    uint32_t radar_gaps = 0U; // instants sans présence confirmée
    bool knock = false;       // frappe annoncée au moins une fois
    int16_t raw[6] = {0, 0, 0, 0, 0, 0};

    void tick(uint16_t piezo_peak = 120U) {
        now_ms += 10U;
        if (now_ms >= retry_ms) {
            readImu();
        }
        if (now_ms % 100U == 0U) {
            e.feedRadarReading(dynamicReading(now_ms), now_ms);
        }
        e.feedPiezoPeak(piezo_peak, now_ms);
        const ProbeDecision d = e.evaluate(now_ms);
        knock = knock || d.cls == AlertClass::StructuralKnock;
        radar_gaps += (d.state == AlertState::Confirmed) ? 0U : 1U;
    }
    void run(uint32_t ms) {
        for (const uint32_t end = now_ms + ms; now_ms < end;) {
            tick();
        }
    }
    /// Un contact ou un coup toutes les 300 ms.
    void runWithShocks(uint32_t ms) {
        for (const uint32_t end = now_ms + ms; now_ms < end;) {
            tick((now_ms % 300U == 0U) ? 1400U : 120U);
        }
    }
    ImuState state() const { return e.imuState(now_ms); }

private:
    void readImu() {
        const int16_t noise = static_cast<int16_t>((now_ms / 10U) % 7U); // jamais deux fois de suite
        const int16_t turn = static_cast<int16_t>((now_ms / 10U) * 262U); // 10 °/s d'un bloc à l'autre
        if (mpu == Mpu::AtRest || mpu == Mpu::Handled) {
            raw[0] = noise;
            raw[1] = -3700;
            raw[2] = 15600;
            raw[3] = (mpu == Mpu::Handled) ? turn : noise;
            raw[4] = -140;
            raw[5] = 70;
        } else if (mpu == Mpu::Asleep) {
            for (int16_t& v : raw) {
                v = 0;
            }
        } // Stuck : dernières valeurs conservées
        const ImuFreezeWatch::Verdict v = watch.check(raw);
        if (v == ImuFreezeWatch::Verdict::Live) {
            e.feedImuAccel(static_cast<int16_t>(raw[0] / 16), static_cast<int16_t>(raw[1] / 16),
                           static_cast<int16_t>(raw[2] / 16), now_ms);
            e.feedImuGyro(raw[3], raw[4], raw[5], now_ms);
        } else if (v == ImuFreezeWatch::Verdict::Frozen) {
            e.notifyImuLost();
            ++losses;
            retry_ms = now_ms + 1000U;
        }
    }
};

void test_imu_freeze_watch_limits(bs::test::SuiteContext& ctx) {
    using Verdict = ImuFreezeWatch::Verdict;
    ImuFreezeWatch w;
    int16_t raw[6] = {-30, -3700, 15600, 403, -140, 70};
    BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Repeated); // un relevé seul ne prouve rien
    for (int16_t& axis : raw) { // un seul axe qui bouge d'un cran suffit à prouver la vie
        ++axis;
        BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Live);
        for (uint32_t i = 1U; i < 50U; ++i) {
            BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Repeated);
        }
    }
    BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Frozen); // 50e répétition : 0,5 s à 100 Hz
    // Relancé mais toujours figé : jamais « vivant », puis de nouveau perdu 0,5 s plus tard.
    for (uint32_t i = 0U; i < 50U; ++i) {
        BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Repeated);
    }
    BS_TEST_CHECK(ctx, w.check(raw) == Verdict::Frozen);
}

void test_imu_frozen_is_unavailable_in_half_a_second(bs::test::SuiteContext& ctx) {
    const Mpu faults[2] = {Mpu::Asleep, Mpu::Stuck}; // registres nuls, puis dernières valeurs
    for (const Mpu fault : faults) {
        ImuRig r;
        r.run(2000U);
        BS_TEST_CHECK(ctx, r.state() == ImuState::Stable && r.losses == 0U);
        r.mpu = fault;
        // En veille, le passage à zéro est encore un changement : 10 ms de plus.
        r.run((fault == Mpu::Asleep) ? 500U : 490U);
        BS_TEST_CHECK(ctx, r.state() != ImuState::Unavailable);
        r.tick();
        BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable && r.losses == 1U);
        // Trame d'alerte : toujours 24 octets, IMU non stable, aucun choc.
        AlertFrameV2 f{};
        AlertFrameV2 back{};
        uint8_t bytes[bs::core::kAlertFrameSize];
        r.runWithShocks(2500U);
        BS_TEST_CHECK(ctx, r.e.poll(r.now_ms, f));
        BS_TEST_CHECK(ctx, bs::core::kAlertFrameSize == 24U);
        BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, bytes, sizeof(bytes)) ==
                               bs::core::AlertFrameStatus::Ok);
        BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(bytes, sizeof(bytes), back) ==
                               bs::core::AlertFrameStatus::Ok);
        BS_TEST_CHECK(ctx, (back.flags & (bs::core::kAlertFlagImuStable |
                                          bs::core::kAlertFlagPiezoShock)) == 0U);
        BS_TEST_CHECK(ctx, back.piezo_shock == 1400U); // la mesure, elle, reste transmise
    }
}

void test_imu_frozen_blocks_false_knocks(bs::test::SuiteContext& ctx) {
    // Le capteur se fige avant, pendant ou bien après une prise en main ; des contacts du
    // boîtier suivent pendant une minute. Aucune frappe, et le radar vote sans interruption.
    const Mpu faults[2] = {Mpu::Asleep, Mpu::Stuck};
    const uint32_t held_ms[4] = {0U, 60U, 200U, 3000U};
    for (const Mpu fault : faults) {
        for (const uint32_t held : held_ms) {
            ImuRig r;
            r.run(2000U);
            r.mpu = Mpu::Handled;
            r.runWithShocks(held);
            r.mpu = fault;
            r.runWithShocks(1000U);
            BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable);
            r.radar_gaps = 0U;
            for (uint32_t i = 0U; i < 60U; ++i) {
                r.runWithShocks(1000U);
                BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable);
            }
            BS_TEST_CHECK(ctx, !r.knock && r.radar_gaps == 0U);
            BS_TEST_CHECK(ctx, r.losses >= 40U && r.losses <= 42U); // une relance par 1,5 s
        }
    }
}

void test_imu_restarted_works_again(bs::test::SuiteContext& ctx) {
    ImuRig r;
    r.run(2000U);
    r.mpu = Mpu::Asleep;
    r.run(510U);
    BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable);
    r.mpu = Mpu::Handled; // relancé 1 s plus tard, Sonde encore en main : piézo ignoré
    r.run(980U);
    BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable);
    r.runWithShocks(3000U);
    BS_TEST_CHECK(ctx, r.state() == ImuState::Moving && !r.knock);
    r.mpu = Mpu::AtRest; // reposée : 1 s de calme, puis deux coups sont confirmés
    r.run(1100U);
    BS_TEST_CHECK(ctx, r.state() == ImuState::Stable && r.losses == 1U);
    r.tick(900U);
    r.run(790U);
    r.tick(900U);
    r.run(400U);
    const ProbeDecision d = r.e.evaluate(r.now_ms);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
    r.run(60000U);
    BS_TEST_CHECK(ctx, r.state() == ImuState::Stable && r.losses == 1U);
}

void test_imu_loss_drops_knocks(bs::test::SuiteContext& ctx) {
    // Frappe confirmée, puis IMU perdue : une prise en main ne pourrait plus la démentir.
    ImuRig r;
    r.run(2000U);
    r.tick(900U);
    r.run(790U);
    r.tick(900U);
    r.run(400U);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms).cls == AlertClass::StructuralKnock);
    r.mpu = Mpu::Stuck;
    r.run(490U);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms).cls == AlertClass::StructuralKnock);
    r.tick();
    BS_TEST_CHECK(ctx, r.state() == ImuState::Unavailable);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms).cls != AlertClass::StructuralKnock);
}

void test_imu_lost_right_after_jolt(bs::test::SuiteContext& ctx) {
    // La Sonde bouge, puis le fil lâche : la secousse encore en attente reste un mouvement.
    ImuRig r;
    r.run(2000U);
    r.e.feedImuAccel(300, -231, 975, r.now_ms);
    r.e.notifyImuLost();
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms + 50U).state == AlertState::Confirmed);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms + 51U).state == AlertState::Idle);
    for (uint32_t t = r.now_ms + 100U; t <= r.now_ms + 500U; t += 100U) {
        r.e.feedRadarReading(dynamicReading(t), t); // IMU indisponible : le radar revote seul
    }
    BS_TEST_CHECK(ctx, r.e.imuState(r.now_ms + 500U) == ImuState::Unavailable);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms + 500U).state == AlertState::Confirmed);
}

// --- P1 : reprise radar après coupure ---
void test_radar_resume_clears_old_votes(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    e.feedRadarReading(dynamicReading(100U), 100U);
    e.feedRadarReading(dynamicReading(200U), 200U);
    // Aucun evaluate() pendant la coupure : la première lecture ne doit pas confirmer.
    const uint32_t back = 200U + bs::hw::kRadarSignalTimeoutMs + 1U;
    e.feedRadarReading(dynamicReading(back), back);
    BS_TEST_CHECK(ctx, e.evaluate(back).state == AlertState::Suspect);
    e.feedRadarReading(dynamicReading(back + 50U), back + 50U);
    e.feedRadarReading(dynamicReading(back + 100U), back + 100U);
    BS_TEST_CHECK(ctx, e.evaluate(back + 100U).state == AlertState::Confirmed);
}

// --- P1 : écrêtage piézo exclu des confirmations ---
void test_piezo_clipped_excluded_from_confirmation(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    settleImu(e, 0U, 700U);
    e.feedPiezoWindow(4095U, true, 700U);
    e.feedPiezoWindow(0U, false, 750U);
    settleImu(e, 710U, 290U);
    e.feedPiezoWindow(4095U, true, 1000U);
    ProbeDecision d = e.evaluate(1000U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Suspect);

    e.feedRadarReading(dynamicReading(1010U), 1010U); // radar Suspect + coups écrêtés
    d = e.evaluate(1010U);
    BS_TEST_CHECK(ctx, d.cls == AlertClass::Presence && d.state == AlertState::Suspect);

    e.feedPiezoWindow(0U, false, 1050U);
    settleImu(e, 1010U, 190U);
    e.feedPiezoWindow(1500U, false, 1200U); // coup propre : corroboration une fois mûr
    BS_TEST_CHECK(ctx, e.evaluate(1200U).state == AlertState::Suspect);
    settleImu(e, 1210U, 240U);
    BS_TEST_CHECK(ctx, e.evaluate(1450U).state == AlertState::Confirmed);

    ProbeEngine k(1U);
    settleImu(k, 0U, 700U);
    k.feedPiezoWindow(1500U, false, 700U);
    k.feedPiezoWindow(0U, false, 750U);
    settleImu(k, 710U, 290U);
    k.feedPiezoWindow(1500U, false, 1000U);
    settleImu(k, 1010U, 240U);
    d = k.evaluate(1250U); // second coup mûr
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

// --- P0 #6 : priorité à la confirmation + cooldown depuis le départ TX réel ---
void test_confirmed_priority_and_tx_start_cooldown(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    AlertFrameV2 f{};
    e.feedRadarReading(dynamicReading(100U), 100U);
    BS_TEST_CHECK(ctx, e.poll(100U, f));
    BS_TEST_CHECK(ctx, f.tinyml_state == static_cast<uint8_t>(AlertState::Suspect));
    e.feedRadarReading(dynamicReading(150U), 150U);
    BS_TEST_CHECK(ctx, !e.poll(150U, f)); // Suspect : cooldown respecté
    e.feedRadarReading(dynamicReading(200U), 200U);
    BS_TEST_CHECK(ctx, e.poll(200U, f)); // Confirmed : immédiat malgré le cooldown
    BS_TEST_CHECK(ctx, f.tinyml_state == static_cast<uint8_t>(AlertState::Confirmed));
    BS_TEST_CHECK(ctx, !e.poll(250U, f)); // une seule trame prioritaire

    e.notifyTxStarted(450U); // TX réel retardé (radio occupée)
    e.feedRadarReading(dynamicReading(900U), 900U);
    BS_TEST_CHECK(ctx, !e.poll(900U, f));
    BS_TEST_CHECK(ctx, e.poll(950U, f));
}

// --- P0 #3 : initialisation bornée du LD2420 ---
void test_ld2420_command_encoding(bs::test::SuiteContext& ctx) {
    uint8_t out[bs::core::kLd2420CmdMaxBytes];
    const size_t n = bs::core::buildLd2420Command(bs::core::kLd2420CmdRestart, nullptr, 0U, out,
                                                  sizeof(out));
    const uint8_t expected[] = {0xFD, 0xFC, 0xFB, 0xFA, 0x02, 0x00, 0x68,
                                0x00, 0x04, 0x03, 0x02, 0x01};
    BS_TEST_CHECK(ctx, n == sizeof(expected) && memcmp(out, expected, n) == 0);
    BS_TEST_CHECK(ctx, bs::core::buildLd2420Command(0x00FFU, nullptr, 0U, out, 11U) == 0U);
}

void test_ld2420_bootstrap_success(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    e.setRadarLink(RadarLink::Booting);
    Ld2420Bootstrap boot;
    boot.start(0U);
    uint8_t cmd[bs::core::kLd2420CmdMaxBytes];
    uint8_t rx[64];

    size_t n = boot.step(0U, e.parser(), cmd, sizeof(cmd));
    BS_TEST_CHECK(ctx, n == 14U && cmdWord(cmd) == bs::core::kLd2420CmdEnableConfig);
    BS_TEST_CHECK(ctx, boot.step(10U, e.parser(), cmd, sizeof(cmd)) == 0U); // attente ACK
    e.feedRadarBytes(rx, ackFrame(bs::core::kLd2420CmdEnableConfig, 0U, rx), 20U);
    n = boot.step(20U, e.parser(), cmd, sizeof(cmd));
    BS_TEST_CHECK(ctx, n == 18U && cmdWord(cmd) == bs::core::kLd2420CmdWriteSysParam);
    BS_TEST_CHECK(ctx, cmd[10] == 0x04U && cmd[11] == 0x00U); // mode énergie 0x04
    e.feedRadarBytes(rx, ackFrame(bs::core::kLd2420CmdWriteSysParam, 0U, rx), 30U);
    n = boot.step(30U, e.parser(), cmd, sizeof(cmd));
    BS_TEST_CHECK(ctx, n == 12U && cmdWord(cmd) == bs::core::kLd2420CmdDisableConfig);
    e.feedRadarBytes(rx, ackFrame(bs::core::kLd2420CmdDisableConfig, 0U, rx), 40U);
    BS_TEST_CHECK(ctx, boot.step(40U, e.parser(), cmd, sizeof(cmd)) == 0U);
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Booting);

    // Lecture pendant l'init : non votante.
    const size_t fl = energyFrame(0x01U, 90U, 3000U, rx);
    BS_TEST_CHECK(ctx, fl == 45U);
    e.feedRadarBytes(rx, fl, 100U);
    BS_TEST_CHECK(ctx, e.evaluate(100U).state == AlertState::Idle);
    BS_TEST_CHECK(ctx, boot.step(100U, e.parser(), cmd, sizeof(cmd)) == 0U);
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Ready && !boot.restartSent());
    e.setRadarLink(boot.link());
    e.feedRadarBytes(rx, fl, 150U);
    BS_TEST_CHECK(ctx, e.evaluate(150U).state == AlertState::Suspect);
}

void test_ld2420_bootstrap_silence_restart_then_degraded(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);
    Ld2420Bootstrap boot;
    boot.start(0U);
    uint8_t cmd[bs::core::kLd2420CmdMaxBytes];
    uint32_t sent_restart = 0U;
    uint32_t sends = 0U;
    // Radar muet : la séquence doit se terminer, bornée, sans jamais bloquer.
    for (uint32_t t = 0U; t < 20000U && boot.link() == RadarLink::Booting; t += 10U) {
        const size_t n = boot.step(t, parser, cmd, sizeof(cmd));
        if (n > 0U) {
            ++sends;
            if (cmdWord(cmd) == bs::core::kLd2420CmdRestart) {
                ++sent_restart;
            }
        }
    }
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Degraded);
    BS_TEST_CHECK(ctx, boot.restartSent() && sent_restart == 1U);
    BS_TEST_CHECK(ctx, sends == 7U); // 3 tentatives + RESTART + 3 tentatives
    BS_TEST_CHECK(ctx, boot.step(30000U, parser, cmd, sizeof(cmd)) == 0U);
}

void test_ld2420_bootstrap_no_energy_frame_restarts(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);
    Ld2420Bootstrap boot;
    boot.start(0U);
    uint8_t cmd[bs::core::kLd2420CmdMaxBytes];
    uint8_t rx[32];
    const uint16_t seq[3] = {bs::core::kLd2420CmdEnableConfig, bs::core::kLd2420CmdWriteSysParam,
                             bs::core::kLd2420CmdDisableConfig};
    uint32_t t = 0U;
    BS_TEST_CHECK(ctx, boot.step(t, parser, cmd, sizeof(cmd)) > 0U);
    for (uint16_t c : seq) {
        t += 10U;
        parser.feedBuffer(rx, ackFrame(c, 0U, rx), t);
        (void)boot.step(t, parser, cmd, sizeof(cmd));
    }
    // ACK reçus mais aucune trame de 45 octets : CMD_RESTART à l'échéance.
    BS_TEST_CHECK(ctx, boot.step(t + 1999U, parser, cmd, sizeof(cmd)) == 0U);
    const size_t n = boot.step(t + 2000U, parser, cmd, sizeof(cmd));
    BS_TEST_CHECK(ctx, n == 12U && cmdWord(cmd) == bs::core::kLd2420CmdRestart);
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Booting);
}

void test_ld2420_parser_ack_and_energy_stats(bs::test::SuiteContext& ctx) {
    Ld2420Parser parser(0U);
    uint8_t rx[64];
    BS_TEST_CHECK(ctx, parser.feedBuffer(rx, ackFrame(0x00FFU, 0U, rx), 10U) == 0U);
    BS_TEST_CHECK(ctx, parser.stats().ack_frames == 1U);
    BS_TEST_CHECK(ctx, parser.lastAck().command == 0x01FFU && parser.lastAck().status == 0U);
    BS_TEST_CHECK(ctx, parser.feedBuffer(rx, energyFrame(0x00U, 0U, 0U, rx), 20U) == 1U);
    BS_TEST_CHECK(ctx, parser.stats().energy_frames == 1U);
    BS_TEST_CHECK(ctx, !parser.latest().has_distance);
    BS_TEST_CHECK(ctx, parser.stats().invalid_frames == 0U);
}

} // namespace

int run_robustness_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "robust_absence_frames_never_alert", test_absence_frames_never_alert);
    bs::test::runTestCase(ctx, "robust_ascii_on_without_range_unknown_distance",
                          test_ascii_on_without_range_has_unknown_distance);
    bs::test::runTestCase(ctx, "robust_ascii_cycle_counts_once", test_ascii_cycle_counts_once);
    bs::test::runTestCase(ctx, "robust_imu_motion_invalidates_confirmed",
                          test_imu_motion_invalidates_confirmed);
    bs::test::runTestCase(ctx, "robust_imu_mute_degraded_then_calm_after_resume",
                          test_imu_mute_degraded_then_calm_after_resume);
    bs::test::runTestCase(ctx, "robust_imu_freeze_watch_limits", test_imu_freeze_watch_limits);
    bs::test::runTestCase(ctx, "robust_imu_frozen_is_unavailable_in_half_a_second",
                          test_imu_frozen_is_unavailable_in_half_a_second);
    bs::test::runTestCase(ctx, "robust_imu_frozen_blocks_false_knocks",
                          test_imu_frozen_blocks_false_knocks);
    bs::test::runTestCase(ctx, "robust_imu_restarted_works_again", test_imu_restarted_works_again);
    bs::test::runTestCase(ctx, "robust_imu_loss_drops_knocks", test_imu_loss_drops_knocks);
    bs::test::runTestCase(ctx, "robust_imu_lost_right_after_jolt", test_imu_lost_right_after_jolt);
    bs::test::runTestCase(ctx, "robust_radar_resume_clears_old_votes", test_radar_resume_clears_old_votes);
    bs::test::runTestCase(ctx, "robust_piezo_clipped_excluded_from_confirmation",
                          test_piezo_clipped_excluded_from_confirmation);
    bs::test::runTestCase(ctx, "robust_confirmed_priority_and_tx_start_cooldown",
                          test_confirmed_priority_and_tx_start_cooldown);
    bs::test::runTestCase(ctx, "robust_ld2420_command_encoding", test_ld2420_command_encoding);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_success", test_ld2420_bootstrap_success);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_silence_restart_then_degraded",
                          test_ld2420_bootstrap_silence_restart_then_degraded);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_no_energy_frame_restarts",
                          test_ld2420_bootstrap_no_energy_frame_restarts);
    bs::test::runTestCase(ctx, "robust_ld2420_parser_ack_and_energy_stats",
                          test_ld2420_parser_ack_and_energy_stats);
    return ctx.failures;
}
