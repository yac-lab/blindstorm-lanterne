// Régressions P0/P1 de l'audit firmware (Équipe Lanterne).
#include <string.h>

#include "core/alert_frame.h"
#include "core/hand_detector.h"
#include "core/ld2420_bootstrap.h"
#include "core/ld2420_parser.h"
#include "core/lora_recovery.h"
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
using bs::core::LoraRecovery;
using bs::core::LoraRxAction;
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
    BS_TEST_CHECK(ctx, feedText(e, "ON\r\nRange 118\r\n", 200U) == 1U);
    BS_TEST_CHECK(ctx, e.evaluate(200U).state == AlertState::Suspect); // un indice, jamais plus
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
    r.run(1250U);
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
    r.run(1250U);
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

// ---------------------------------------------------------------------------
// Ampli du piézo sans courant (banc 2026-12-25) : son entrée flottante capte les émissions du
// radar. Sonde posée, radar sur l'opérateur, une fenêtre piézo toutes les 32 ms.
// ---------------------------------------------------------------------------
struct AmpRig {
    static constexpr uint16_t kRestLevel = 1890U; // ampli alimenté

    ProbeEngine e{1U};
    uint32_t now_ms = 0U;
    uint32_t count = 0U;
    bool knock = false;    // frappe confirmée (la présence du radar masque un coup isolé)
    bool radar_ok = false; // présence confirmée par le radar à la dernière fenêtre

    void window(uint16_t level, uint16_t peak) {
        for (const uint32_t end = now_ms + 32U; now_ms < end; ++now_ms) {
            if (now_ms % 10U == 0U) {
                e.feedImuAccel(0, 0, 1000, now_ms);
                e.feedImuGyro(0, 0, 0, now_ms);
            }
            if (now_ms % 100U == 0U) {
                e.feedRadarReading(dynamicReading(now_ms), now_ms);
            }
        }
        e.feedPiezoLevel(level);
        e.feedPiezoPeak(peak, now_ms);
        const ProbeDecision d = e.evaluate(now_ms);
        knock = knock || d.cls == AlertClass::StructuralKnock;
        radar_ok = d.cls == AlertClass::Presence && d.state == AlertState::Confirmed;
    }
    void powered(uint32_t windows) {
        for (uint32_t i = 0U; i < windows; ++i) {
            window(kRestLevel, 130U);
        }
    }
    /// Panne mesurée : niveau de 52 à 373, une émission du radar toutes les ~100 ms.
    void unpowered(uint32_t windows, uint16_t extra_level = 0U) {
        for (uint32_t i = 0U; i < windows; ++i, ++count) {
            const bool burst = count % 3U == 0U;
            window(static_cast<uint16_t>((burst ? 373U : 52U) + extra_level), burst ? 500U : 60U);
        }
    }
};

void test_piezo_amp_unpowered_never_alerts(bs::test::SuiteContext& ctx) {
    // Témoin : le même bruit autour du niveau normal est pris pour des coups.
    AmpRig fooled;
    fooled.unpowered(100U, 1500U);
    BS_TEST_CHECK(ctx, fooled.knock);

    AmpRig boot; // panne présente dès le démarrage, puis pendant une minute
    boot.unpowered(16U);
    AlertFrameV2 f{};
    BS_TEST_CHECK(ctx, boot.e.poll(boot.now_ms, f)); // crêtes d'avant le verdict
    for (uint32_t i = 0U; i < 60U; ++i) {
        boot.unpowered(32U);
        BS_TEST_CHECK(ctx, boot.e.poll(boot.now_ms, f));
        BS_TEST_CHECK(ctx, f.piezo_shock == 0U);
        BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagPiezoShock) == 0U);
        BS_TEST_CHECK(ctx, (f.flags & bs::core::kAlertFlagImuStable) != 0U && boot.radar_ok);
    }
    BS_TEST_CHECK(ctx, !boot.knock);
}

void test_piezo_amp_lost_then_restored(bs::test::SuiteContext& ctx) {
    AmpRig r;
    r.powered(40U);
    r.unpowered(200U); // le courant se coupe en marche
    BS_TEST_CHECK(ctx, !r.knock && r.radar_ok);
    // Courant revenu : 0,5 s de niveau normal à prouver, puis les coups comptent de nouveau.
    r.powered(14U);
    r.window(AmpRig::kRestLevel, 1500U); // 15e fenêtre : encore ignoré
    r.powered(16U);
    r.window(AmpRig::kRestLevel, 1500U);
    r.powered(45U); // 1,2 s pour mûrir
    BS_TEST_CHECK(ctx, !r.knock); // un seul coup compté
    r.window(AmpRig::kRestLevel, 1500U);
    r.powered(45U);
    BS_TEST_CHECK(ctx, r.knock);
    // Une frappe déjà annoncée ne survit pas à la panne : rien ne la garantit plus.
    r.unpowered(16U);
    BS_TEST_CHECK(ctx, r.e.evaluate(r.now_ms).cls != AlertClass::StructuralKnock);
}

void test_piezo_level_limits_and_strong_knocks(bs::test::SuiteContext& ctx) {
    // Un coup si fort qu'il déplace le niveau pendant 15 fenêtres (0,48 s) compte ; une de
    // plus, et c'est une panne.
    const uint16_t shifted[2] = {999U, 3001U};
    for (const uint16_t level : shifted) {
        for (uint32_t windows = 15U; windows <= 16U; ++windows) {
            AmpRig r;
            r.powered(40U);
            for (uint32_t i = 0U; i < windows; ++i) {
                r.window(level, (i == 0U) ? 2800U : 130U);
            }
            r.powered(16U);
            r.window(AmpRig::kRestLevel, 1500U); // second coup, ampli alimenté
            r.powered(45U);
            BS_TEST_CHECK(ctx, r.knock == (windows == 15U));
        }
    }
    const uint16_t accepted[2] = {1000U, 3000U}; // limites incluses
    for (const uint16_t level : accepted) {
        AmpRig r;
        for (uint32_t i = 0U; i < 100U; ++i) {
            r.window(level, (i == 40U || i == 60U) ? 1500U : 130U);
        }
        BS_TEST_CHECK(ctx, r.knock);
    }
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

// --- V2 P0 : réception LoRa refusée, reprise puis panne déclarée ---

// Radio simulée avec l'enchaînement de hal_lora.cpp : receive() à chaque tour, ré-init par
// poll() dès que la pause est écoulée.
struct RadioRig {
    LoraRecovery recovery;
    bool init_ok = true;
    bool rx_ok = true;
    bool ready = true;
    bool listening = true;
    uint32_t now_ms = 0U;
    uint32_t retry_ms = 0U;
    uint32_t rx_tries = 0U;
    uint32_t inits = 0U;
    uint32_t faults = 0U;

    void tick() {
        now_ms += 10U;
        if (!ready) {
            if (now_ms >= retry_ms) {
                ++inits;
                ready = init_ok;
                if (ready) {
                    listen();
                } else {
                    fault();
                }
            }
        } else if (!listening) {
            listen();
        }
    }
    void run(uint32_t ms) {
        for (const uint32_t end = now_ms + ms; now_ms < end;) {
            tick();
        }
    }
    /// La réception tombe (`init` faux : la puce ne répond plus du tout).
    void breakDown(bool init) {
        init_ok = init;
        rx_ok = false;
        listening = false;
    }
    void repair() { init_ok = rx_ok = true; }

private:
    void listen() {
        ++rx_tries;
        listening = rx_ok;
        if (listening) {
            recovery.noteListening();
            return;
        }
        switch (recovery.noteRxFailure()) {
            case LoraRxAction::Retry:
                break;
            case LoraRxAction::Reinit:
                ready = false;
                retry_ms = now_ms;
                break;
            case LoraRxAction::Fault:
                fault();
                break;
        }
    }
    void fault() {
        ++faults;
        ready = false;
        retry_ms = now_ms + recovery.nextPauseMs();
    }
};

void test_lora_rx_failures_reinit_then_fault(bs::test::SuiteContext& ctx) {
    LoraRecovery r;
    for (uint32_t failure = 1U; failure <= 1000U; ++failure) {
        const LoraRxAction expected = (failure == 5U)   ? LoraRxAction::Reinit
                                      : (failure < 10U) ? LoraRxAction::Retry
                                                        : LoraRxAction::Fault;
        BS_TEST_CHECK(ctx, r.noteRxFailure() == expected);
    }
    r.noteListening(); // réception rétablie : tout repart de zéro
    for (uint32_t failure = 1U; failure < 5U; ++failure) {
        BS_TEST_CHECK(ctx, r.noteRxFailure() == LoraRxAction::Retry);
    }
    r.noteListening(); // des échecs isolés ne s'additionnent jamais
    BS_TEST_CHECK(ctx, r.noteRxFailure() == LoraRxAction::Retry);
}

void test_lora_transient_rx_failure_recovers(bs::test::SuiteContext& ctx) {
    RadioRig r; // moins de 5 refus : ni ré-init, ni panne
    r.breakDown(true);
    r.run(40U);
    r.repair();
    r.run(10U);
    BS_TEST_CHECK(ctx, r.listening && r.inits == 0U && r.faults == 0U);

    RadioRig s; // puce déréglée : une seule ré-init suffit, sans pause
    s.breakDown(true);
    s.run(50U);
    BS_TEST_CHECK(ctx, !s.ready && s.faults == 0U);
    s.repair();
    s.run(10U);
    BS_TEST_CHECK(ctx, s.ready && s.listening && s.inits == 1U && s.faults == 0U);
}

void test_lora_dead_rx_is_declared_and_spaced(bs::test::SuiteContext& ctx) {
    // Réception impossible pendant une heure, que l'init réussisse ou non : panne déclarée,
    // essais espacés de 5 à 60 s, puis reprise complète.
    const bool init_works[2] = {true, false};
    for (const bool init : init_works) {
        RadioRig r;
        r.breakDown(init);
        r.run(1000U);
        BS_TEST_CHECK(ctx, !r.ready && r.faults == 1U && r.inits == 1U);
        BS_TEST_CHECK(ctx, r.rx_tries == (init ? 10U : 5U));
        uint32_t last_ms = r.now_ms;
        uint32_t inits = r.inits;
        uint32_t gap_ms = 0U; // dernier écart entre deux ré-initialisations
        for (const uint32_t end = r.now_ms + 3600000U; r.now_ms < end;) {
            r.tick();
            if (r.inits != inits) {
                const uint32_t since = r.now_ms - last_ms;
                BS_TEST_CHECK(ctx, since >= gap_ms && since <= 60010U);
                gap_ms = since;
                last_ms = r.now_ms;
                inits = r.inits;
            }
        }
        BS_TEST_CHECK(ctx, gap_ms == 60000U && r.inits <= 65U && !r.ready);
        r.repair();
        r.run(60010U);
        BS_TEST_CHECK(ctx, r.ready && r.listening);
        const uint32_t faults = r.faults;
        r.breakDown(init); // la panne suivante repart de la pause la plus courte
        r.run(5200U);
        BS_TEST_CHECK(ctx, r.faults == faults + 2U);
    }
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
    uint32_t t = 0U;
    // Radar muet : la séquence doit se terminer, bornée, sans jamais bloquer.
    for (; t < 20000U && boot.link() == RadarLink::Booting; t += 10U) {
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
    // Pause de 5 s, puis nouvel essai en arrière-plan : le mode dégradé reste affiché.
    size_t n = 0U;
    const uint32_t degraded_ms = t - 10U;
    for (; n == 0U && t < 20000U; t += 10U) {
        n = boot.step(t, parser, cmd, sizeof(cmd));
    }
    BS_TEST_CHECK(ctx, t - 10U == degraded_ms + 5000U);
    BS_TEST_CHECK(ctx, n == 14U && cmdWord(cmd) == bs::core::kLd2420CmdEnableConfig);
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Degraded && boot.relaunches() == 1U);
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
    for (uint32_t waited_ms = 10U; waited_ms < 2000U; waited_ms += 10U) {
        BS_TEST_CHECK(ctx, boot.step(t + waited_ms, parser, cmd, sizeof(cmd)) == 0U);
    }
    const size_t n = boot.step(t + 2000U, parser, cmd, sizeof(cmd));
    BS_TEST_CHECK(ctx, n == 12U && cmdWord(cmd) == bs::core::kLd2420CmdRestart);
    BS_TEST_CHECK(ctx, boot.link() == RadarLink::Booting);
}

// --- V2 P0 : redémarrage silencieux du LD2420, mode texte plafonné à un indice ---

enum class Radar : uint8_t { Off, Text, Energy };

// LD2420 simulé, relié au moteur comme dans probeLoop(). Il démarre en mode texte d'usine,
// passe en mode énergie sur commande et l'oublie à chaque redémarrage. Pièce vide : écho
// fantôme à 105 cm, aux énergies faibles.
struct RadarRig {
    ProbeEngine e{1U};
    Ld2420Bootstrap boot;
    Radar mode = Radar::Text;
    bool deaf = false;    // fil vers le radar coupé : les commandes n'arrivent plus
    bool someone = false; // une personne à 90 cm
    uint32_t now_ms;
    uint32_t commands = 0U;
    uint32_t restarts = 0U;      // CMD_RESTART envoyés
    uint32_t last_cmd_ms = 0U;
    uint32_t confirmed = 0U;     // instants « présence confirmée »
    uint32_t hints = 0U;         // instants « indice »

    explicit RadarRig(uint32_t t0 = 0U) : now_ms(t0) {
        e.reset(t0);
        boot.start(t0);
        e.setRadarLink(boot.link());
    }

    /// Microcoupure : 1 s de démarrage, puis le mode texte, sans rien signaler.
    void powerCycle() {
        mode = Radar::Text;
        config_ = false;
        wakes_in_ms_ = 1000U;
    }
    void tick(uint16_t piezo_peak = 120U) {
        now_ms += 10U;
        uint8_t buf[64];
        const size_t cmd_len = boot.step(now_ms, e.parser(), buf, sizeof(buf));
        uint16_t acked = 0U;
        if (cmd_len > 0U) {
            ++commands;
            last_cmd_ms = now_ms;
            restarts += (cmdWord(buf) == bs::core::kLd2420CmdRestart) ? 1U : 0U;
            acked = execute(buf);
        }
        e.setRadarLink(boot.link());
        if (acked != 0U) {
            e.feedRadarBytes(buf, ackFrame(acked, 0U, buf), now_ms);
        }
        wakes_in_ms_ -= (wakes_in_ms_ > 0U) ? 10U : 0U;
        phase_ms_ += 10U;
        if (phase_ms_ >= 110U && mode != Radar::Off && !config_ && wakes_in_ms_ == 0U) {
            phase_ms_ = 0U;
            if (mode == Radar::Text) {
                feedText(e, someone ? "ON\r\nRange 90\r\n" : "ON\r\nRange 105\r\n", now_ms);
            } else {
                e.feedRadarBytes(buf, someone ? energyFrame(0x01U, 90U, 3000U, buf)
                                              : energyFrame(0x01U, 105U, 300U, buf), now_ms);
            }
        }
        e.feedImuAccel(0, 0, 1000, now_ms);
        e.feedImuGyro(0, 0, 0, now_ms);
        e.feedPiezoPeak(piezo_peak, now_ms);
        const ProbeDecision d = decision();
        confirmed += (d.state == AlertState::Confirmed && d.cls == AlertClass::Presence) ? 1U : 0U;
        hints += (d.state == AlertState::Suspect && d.cls == AlertClass::Presence) ? 1U : 0U;
    }
    void run(uint32_t ms) {
        for (uint32_t done = 0U; done < ms; done += 10U) {
            tick();
        }
    }
    /// Durée (ms) avant que la liaison atteigne `link`, `max_ms` au plus.
    uint32_t runUntil(RadarLink link, uint32_t max_ms) {
        uint32_t done = 0U;
        for (; done < max_ms && boot.link() != link; done += 10U) {
            tick();
        }
        return done;
    }
    ProbeDecision decision() { return e.evaluate(now_ms); }

private:
    /// Exécute une commande ; retourne celle à acquitter, 0 si aucune.
    uint16_t execute(const uint8_t* frame) {
        const uint16_t cmd = cmdWord(frame);
        if (deaf || mode == Radar::Off || wakes_in_ms_ > 0U) {
            return 0U;
        }
        if (cmd == bs::core::kLd2420CmdRestart) {
            powerCycle();
            return 0U;
        }
        if (cmd == bs::core::kLd2420CmdWriteSysParam && config_) {
            mode = (frame[10] == 0x04U) ? Radar::Energy : Radar::Text;
        }
        config_ = (cmd != bs::core::kLd2420CmdDisableConfig);
        return cmd;
    }

    bool config_ = false; // configuration ouverte : aucune mesure envoyée
    uint32_t wakes_in_ms_ = 0U;
    uint32_t phase_ms_ = 0U;
};

void test_radar_silent_restart_is_repaired(bs::test::SuiteContext& ctx) {
    RadarRig r;
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Ready, 1000U) < 500U && r.commands == 3U);
    r.run(3000U);
    BS_TEST_CHECK(ctx, r.hints == 0U && r.confirmed == 0U); // pièce vide

    r.powerCycle(); // aucune erreur visible : le radar renvoie du texte, le lien reste « Ready »
    const uint32_t lost_ms = r.runUntil(RadarLink::Booting, 10000U);
    BS_TEST_CHECK(ctx, lost_ms >= 1800U && lost_ms <= 2010U);
    BS_TEST_CHECK(ctx, r.hints > 0U); // l'écho fantôme a été vu pendant 1 s, en simple indice
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Ready, 5000U) < 500U);
    BS_TEST_CHECK(ctx, r.boot.relaunches() == 1U && r.commands == 6U && r.restarts == 0U);
    r.hints = 0U;
    r.run(60000U);
    BS_TEST_CHECK(ctx, r.hints == 0U && r.confirmed == 0U && r.commands == 6U);

    r.someone = true; // le radar réparé détecte de nouveau
    r.run(500U);
    BS_TEST_CHECK(ctx, r.decision().state == AlertState::Confirmed);
}

void test_radar_text_mode_never_confirms(bs::test::SuiteContext& ctx) {
    // Radar bloqué en mode texte : l'écho fantôme reste un indice, si longtemps qu'il dure.
    RadarRig r;
    r.deaf = true;
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Degraded, 10000U) < 5000U);
    r.run(600000U);
    BS_TEST_CHECK(ctx, r.confirmed == 0U && r.hints > 59000U);
    ProbeDecision d = r.decision();
    BS_TEST_CHECK(ctx, d.cls == AlertClass::Presence && d.confidence_pct == 60U);

    r.tick(900U); // un coup isolé ne confirme pas l'écho...
    r.run(1250U);
    BS_TEST_CHECK(ctx, r.confirmed == 0U && r.decision().state == AlertState::Suspect);
    r.tick(900U); // ... deux coups confirment toujours une frappe
    r.run(1250U);
    d = r.decision();
    BS_TEST_CHECK(ctx, d.cls == AlertClass::StructuralKnock && d.state == AlertState::Confirmed);
}

void test_radar_text_then_energy_needs_three_votes(bs::test::SuiteContext& ctx) {
    ProbeEngine e(1U);
    for (uint32_t t = 100U; t <= 1000U; t += 100U) {
        feedText(e, "ON\r\nRange 105\r\n", t);
    }
    e.feedRadarReading(dynamicReading(1100U), 1100U); // les lectures texte ne comptent pas
    e.feedRadarReading(dynamicReading(1200U), 1200U);
    BS_TEST_CHECK(ctx, e.evaluate(1200U).state == AlertState::Suspect);
    e.feedRadarReading(dynamicReading(1300U), 1300U);
    BS_TEST_CHECK(ctx, e.evaluate(1300U).state == AlertState::Confirmed);
    feedText(e, "ON\r\nRange 105\r\n", 1400U); // retour en mode texte : plus rien de confirmé
    BS_TEST_CHECK(ctx, e.evaluate(1400U).state == AlertState::Suspect);
}

void test_radar_relaunches_are_spaced(bs::test::SuiteContext& ctx) {
    // Radar débranché pendant 10 min : essais bornés et espacés, puis reprise au retour.
    RadarRig r;
    r.run(3000U);
    r.mode = Radar::Off;
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Degraded, 20000U) < 7000U);
    BS_TEST_CHECK(ctx, r.commands == 3U + 7U);
    uint32_t quietest_ms = 0xFFFFFFFFU; // plus court silence entre deux commandes
    uint32_t pauses = 0U;               // silences de 5 s et plus
    for (uint32_t done = 0U; done < 600000U; done += 10U) {
        const uint32_t before = r.commands;
        const uint32_t since = r.now_ms + 10U - r.last_cmd_ms;
        r.tick();
        BS_TEST_CHECK(ctx, r.boot.link() == RadarLink::Degraded);
        if (r.commands != before) {
            quietest_ms = (since < quietest_ms) ? since : quietest_ms;
            pauses += (since >= 5000U) ? 1U : 0U;
        }
    }
    BS_TEST_CHECK(ctx, quietest_ms >= 300U);
    BS_TEST_CHECK(ctx, pauses >= 60U && pauses <= 66U && pauses == r.boot.relaunches() - 1U);
    BS_TEST_CHECK(ctx, r.commands <= 3U + 7U * (pauses + 1U));
    BS_TEST_CHECK(ctx, r.e.isRadarLost(r.now_ms));

    r.powerCycle(); // rebranché
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Ready, 20000U) < 10000U);
    r.someone = true;
    r.run(500U);
    BS_TEST_CHECK(ctx, r.decision().state == AlertState::Confirmed);
}

void test_radar_pause_is_not_a_silence(bs::test::SuiteContext& ctx) {
    // Balayage RF ou radar masqué : UART non lu et step() non appelé. Aucune relance.
    const uint32_t pauses_ms[4] = {240U, 1900U, 20000U, 3600000U};
    for (const uint32_t pause : pauses_ms) {
        for (uint32_t init_ms = 10U; init_ms <= 400U; init_ms += 10U) { // init comprise
            RadarRig r;
            r.run(init_ms);
            r.now_ms += pause;
            r.run(3000U);
            BS_TEST_CHECK(ctx, r.boot.link() == RadarLink::Ready && r.boot.relaunches() == 0U);
            BS_TEST_CHECK(ctx, r.restarts == 0U && r.commands == 3U);
        }
    }
    // Redémarrage du radar pendant la pause : vu 2 s après la reprise.
    RadarRig r;
    r.run(3000U);
    r.powerCycle();
    r.now_ms += 20000U;
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Booting, 10000U) <= 2010U);
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Ready, 5000U) < 500U && r.confirmed == 0U);
}

void test_radar_watch_stays_quiet_in_energy_mode(bs::test::SuiteContext& ctx) {
    // Une heure en mode énergie, passage de millis() par zéro compris : aucune commande.
    RadarRig r(0xFFFFFFFFU - 1800000U);
    r.run(3000U);
    BS_TEST_CHECK(ctx, r.boot.link() == RadarLink::Ready);
    for (uint32_t i = 0U; i < 60U; ++i) {
        r.someone = (i % 2U) != 0U;
        r.run(60000U);
        BS_TEST_CHECK(ctx, r.boot.link() == RadarLink::Ready && r.commands == 3U);
    }
    BS_TEST_CHECK(ctx, r.boot.relaunches() == 0U);
}

void test_radar_energy_frames_end_degraded(bs::test::SuiteContext& ctx) {
    // Seule la carte a redémarré et le radar n'entend plus rien : ses trames d'énergie
    // suffisent à prouver son mode, sans le relancer.
    RadarRig r;
    r.mode = Radar::Energy;
    r.deaf = true;
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Degraded, 10000U) < 5000U);
    BS_TEST_CHECK(ctx, r.runUntil(RadarLink::Ready, 1000U) <= 120U);
    r.run(60000U);
    BS_TEST_CHECK(ctx, r.boot.link() == RadarLink::Ready && r.commands == 7U);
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
    bs::test::runTestCase(ctx, "robust_piezo_amp_unpowered_never_alerts",
                          test_piezo_amp_unpowered_never_alerts);
    bs::test::runTestCase(ctx, "robust_piezo_amp_lost_then_restored",
                          test_piezo_amp_lost_then_restored);
    bs::test::runTestCase(ctx, "robust_piezo_level_limits_and_strong_knocks",
                          test_piezo_level_limits_and_strong_knocks);
    bs::test::runTestCase(ctx, "robust_confirmed_priority_and_tx_start_cooldown",
                          test_confirmed_priority_and_tx_start_cooldown);
    bs::test::runTestCase(ctx, "robust_lora_rx_failures_reinit_then_fault",
                          test_lora_rx_failures_reinit_then_fault);
    bs::test::runTestCase(ctx, "robust_lora_transient_rx_failure_recovers",
                          test_lora_transient_rx_failure_recovers);
    bs::test::runTestCase(ctx, "robust_lora_dead_rx_is_declared_and_spaced",
                          test_lora_dead_rx_is_declared_and_spaced);
    bs::test::runTestCase(ctx, "robust_ld2420_command_encoding", test_ld2420_command_encoding);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_success", test_ld2420_bootstrap_success);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_silence_restart_then_degraded",
                          test_ld2420_bootstrap_silence_restart_then_degraded);
    bs::test::runTestCase(ctx, "robust_ld2420_bootstrap_no_energy_frame_restarts",
                          test_ld2420_bootstrap_no_energy_frame_restarts);
    bs::test::runTestCase(ctx, "robust_radar_silent_restart_is_repaired",
                          test_radar_silent_restart_is_repaired);
    bs::test::runTestCase(ctx, "robust_radar_text_mode_never_confirms",
                          test_radar_text_mode_never_confirms);
    bs::test::runTestCase(ctx, "robust_radar_text_then_energy_needs_three_votes",
                          test_radar_text_then_energy_needs_three_votes);
    bs::test::runTestCase(ctx, "robust_radar_relaunches_are_spaced",
                          test_radar_relaunches_are_spaced);
    bs::test::runTestCase(ctx, "robust_radar_pause_is_not_a_silence",
                          test_radar_pause_is_not_a_silence);
    bs::test::runTestCase(ctx, "robust_radar_watch_stays_quiet_in_energy_mode",
                          test_radar_watch_stays_quiet_in_energy_mode);
    bs::test::runTestCase(ctx, "robust_radar_energy_frames_end_degraded",
                          test_radar_energy_frames_end_degraded);
    bs::test::runTestCase(ctx, "robust_ld2420_parser_ack_and_energy_stats",
                          test_ld2420_parser_ack_and_energy_stats);
    return ctx.failures;
}
