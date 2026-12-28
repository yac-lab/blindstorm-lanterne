#include <stddef.h>
#include <string.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "core/tactical_msg.h"
#include "test_harness.h"

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::LoraTurnTaking;
using bs::core::LoraTxArbiter;
using bs::core::ProbeEngine;
using bs::core::RadarReading;
using bs::core::RadarTargetState;
using bs::core::TacticalMsgFrame;
using bs::core::TacticalTxQueue;
using Turn = LoraTxArbiter::Turn;

// ----------------------------------------------------------------------------
// Règles de l'arbitre
// ----------------------------------------------------------------------------

AlertFrameV2 makeFrame(AlertState state, AlertClass cls, uint8_t flags = 0U) noexcept {
    AlertFrameV2 f{};
    f.tinyml_state = static_cast<uint8_t>(state);
    f.tinyml_class = static_cast<uint8_t>(cls);
    f.flags = flags;
    return f;
}

/// La Trame telle qu'elle partira.
AlertFrameV2 queue(LoraTxArbiter& a, AlertFrameV2 frame, bool replaces_waiting = false) noexcept {
    a.queueAlert(frame, replaces_waiting);
    return frame;
}

void test_arbiter_single_candidate(bs::test::SuiteContext& ctx) {
    LoraTxArbiter a;
    BS_TEST_CHECK(ctx, a.next(false, false) == Turn::None);
    BS_TEST_CHECK(ctx, a.next(false, true) == Turn::Message);
    queue(a, makeFrame(AlertState::Idle, AlertClass::None));
    BS_TEST_CHECK(ctx, a.next(true, false) == Turn::Alert);
    // Seul en attente, un message peut en suivre un autre.
    a.noteMessageSent();
    BS_TEST_CHECK(ctx, a.next(false, true) == Turn::Message);
}

void test_arbiter_turns_alternate(bs::test::SuiteContext& ctx) {
    LoraTxArbiter a;
    const AlertFrameV2 same = makeFrame(AlertState::Confirmed, AlertClass::Presence);
    queue(a, same);
    a.noteAlertSent(false); // alerte déjà connue du QG
    for (int i = 0; i < 20; ++i) {
        queue(a, same);
        BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Message);
        a.noteMessageSent();
        BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Alert); // jamais deux messages de suite
        a.noteAlertSent(true);
    }
}

void test_arbiter_new_alert_or_knock_first(bs::test::SuiteContext& ctx) {
    struct Case {
        AlertState sent_state;
        AlertClass sent_class;
        AlertState state;
        AlertClass cls;
        uint8_t flags;
        Turn turn;
    };
    constexpr uint8_t kKnock = bs::core::kAlertFlagPiezoShock;
    constexpr uint8_t kStable = bs::core::kAlertFlagImuStable;
    const Case cases[] = {
        // Nouvelle alerte : état plus élevé, ou autre classe confirmée.
        {AlertState::Idle, AlertClass::None, AlertState::Suspect, AlertClass::Presence, kStable,
         Turn::Alert},
        {AlertState::Idle, AlertClass::None, AlertState::Confirmed, AlertClass::VitalSign, 0U, Turn::Alert},
        {AlertState::Suspect, AlertClass::Presence, AlertState::Confirmed, AlertClass::Presence, 0U, Turn::Alert},
        {AlertState::Confirmed, AlertClass::Presence, AlertState::Confirmed, AlertClass::StructuralKnock,
         0U, Turn::Alert},
        // Coup tout juste compté, même sans changement d'état.
        {AlertState::Confirmed, AlertClass::Presence, AlertState::Confirmed, AlertClass::Presence, kKnock,
         Turn::Alert},
        // Au repos : le battement d'abord, comme toujours.
        {AlertState::Idle, AlertClass::None, AlertState::Idle, AlertClass::None, kStable, Turn::Alert},
        {AlertState::Confirmed, AlertClass::Presence, AlertState::Idle, AlertClass::None, 0U, Turn::Alert},
        // Alerte déjà connue du QG : au tour du message.
        {AlertState::Confirmed, AlertClass::Presence, AlertState::Confirmed, AlertClass::Presence, kStable,
         Turn::Message},
        {AlertState::Suspect, AlertClass::Presence, AlertState::Suspect, AlertClass::VitalSign, 0U,
         Turn::Message},
        {AlertState::Confirmed, AlertClass::Presence, AlertState::Suspect, AlertClass::Presence, 0U,
         Turn::Message},
    };
    for (const Case& c : cases) {
        LoraTxArbiter a;
        queue(a, makeFrame(c.sent_state, c.sent_class));
        a.noteAlertSent(false);
        queue(a, makeFrame(c.state, c.cls, c.flags));
        BS_TEST_CHECK(ctx, a.next(true, true) == c.turn);
        BS_TEST_CHECK(ctx, a.next(true, false) == Turn::Alert);
    }
    // Comparée à la dernière Trame partie, pas à celle qu'elle remplace.
    LoraTxArbiter a;
    queue(a, makeFrame(AlertState::Confirmed, AlertClass::Presence));
    queue(a, makeFrame(AlertState::Confirmed, AlertClass::Presence));
    BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Alert);
}

void test_arbiter_overtakes_are_bounded(bs::test::SuiteContext& ctx) {
    LoraTxArbiter a;
    const AlertFrameV2 knock =
        makeFrame(AlertState::Confirmed, AlertClass::StructuralKnock, bs::core::kAlertFlagPiezoShock);
    for (int i = 0; i < 10; ++i) { // longue série de coups sans message : aucun crédit perdu
        queue(a, knock);
        a.noteAlertSent(false);
    }
    for (int round = 0; round < 5; ++round) {
        for (uint8_t i = 0U; i < LoraTxArbiter::kMaxOvertakes; ++i) {
            queue(a, knock);
            BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Alert);
            a.noteAlertSent(true);
        }
        queue(a, knock);
        BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Message);
        a.noteMessageSent();
    }

    // Alerte qui monte (suspecte, confirmée, puis un coup) : entière devant le message.
    LoraTxArbiter rising;
    const AlertFrameV2 steps[] = {
        makeFrame(AlertState::Suspect, AlertClass::Presence),
        makeFrame(AlertState::Confirmed, AlertClass::Presence),
        makeFrame(AlertState::Confirmed, AlertClass::Presence, bs::core::kAlertFlagPiezoShock),
    };
    for (const AlertFrameV2& step : steps) {
        queue(rising, step);
        BS_TEST_CHECK(ctx, rising.next(true, true) == Turn::Alert);
        rising.noteAlertSent(true);
    }
}

void test_arbiter_replacement_keeps_knock(bs::test::SuiteContext& ctx) {
    constexpr uint8_t kKnock = bs::core::kAlertFlagPiezoShock;
    constexpr uint8_t kStable = bs::core::kAlertFlagImuStable;
    AlertFrameV2 knock = makeFrame(AlertState::Confirmed, AlertClass::Presence, kKnock);
    knock.piezo_shock = 900U;
    AlertFrameV2 calm = makeFrame(AlertState::Confirmed, AlertClass::Presence, kStable);
    calm.piezo_shock = 120U;

    LoraTxArbiter a;
    queue(a, calm);
    a.noteAlertSent(false);
    // Trame du coup remplacée deux fois avant de partir : coup et crête gardés, priorité aussi.
    queue(a, knock);
    for (int i = 0; i < 2; ++i) {
        const AlertFrameV2 kept = queue(a, calm, true);
        BS_TEST_CHECK(ctx, kept.flags == (kKnock | kStable) && kept.piezo_shock == 900U);
    }
    BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Alert);
    // Un coup plus fort garde sa propre crête.
    AlertFrameV2 louder = knock;
    louder.piezo_shock = 1500U;
    BS_TEST_CHECK(ctx, queue(a, louder, true).piezo_shock == 1500U);
    // Une fois parti, le coup n'est pas annoncé de nouveau.
    a.noteAlertSent(false);
    const AlertFrameV2 after = queue(a, calm);
    BS_TEST_CHECK(ctx, after.flags == kStable && after.piezo_shock == 120U);
    BS_TEST_CHECK(ctx, a.next(true, true) == Turn::Message);
    // Sans coup, la Trame qui remplace passe telle quelle.
    BS_TEST_CHECK(ctx, queue(a, calm, true).flags == kStable);
}

// ----------------------------------------------------------------------------
// Sonde simulée au pas de 1 ms : ordre de probeLoop() et serviceLora() (src/main.cpp), avec
// les vraies classes ; la radio n'est représentée que par ses durées d'émission.
// ----------------------------------------------------------------------------

// SF10, 125 kHz (8,192 ms par symbole), CR 4/5, préambule 8, en-tête explicite et CRC.
constexpr uint32_t airtimeMs(size_t payload) noexcept {
    const uint32_t blocks = (8U * static_cast<uint32_t>(payload) + 4U + 39U) / 40U;
    const uint32_t quarter_symbols = 49U + 32U + 20U * blocks;
    return (quarter_symbols * 2048U + 999U) / 1000U;
}
static_assert(airtimeMs(bs::core::kAlertFrameSize) == 371U, "Trame d'alerte : 371 ms");
static_assert(airtimeMs(bs::core::kTacticalMsgMaxSize) == 658U, "Message de 48 octets : 658 ms");

// Départ d'une Trame -> radio de nouveau libre ; pire écart entre deux Trames quand un message
// s'intercale.
constexpr uint32_t kAlertSlotMs = airtimeMs(bs::core::kAlertFrameSize) + bs::hw::kLoraListenAfterTxMs;
constexpr uint32_t kMessageSlotMaxMs =
    airtimeMs(bs::core::kTacticalMsgMaxSize) + bs::hw::kLoraListenAfterTxMs;
constexpr uint32_t kAlertGapMaxMs = kAlertSlotMs + kMessageSlotMaxMs;
constexpr uint32_t kStationDedupMs = 5000U; // Station : seconde copie reconnue en deçà
constexpr uint32_t kNever = 0xFFFFFFFFUL;

// Trames réelles data/radar_bench/ (cf. test_probe_engine.cpp).
RadarReading radarReading(uint32_t ts, bool present) noexcept {
    RadarReading r{};
    r.timestamp_ms = ts;
    r.has_gate_energies = true;
    if (present) {
        r.distance_cm = 90U;
        r.state = RadarTargetState::Moving;
        r.gate_energies = {11773, 18845, 35730, 1429, 481, 130, 205, 81, 29, 29, 26, 20, 18, 13, 17, 13};
    } else {
        r.distance_cm = 105U;
        r.state = RadarTargetState::None;
        r.gate_energies = {14485, 3940, 58, 10, 10, 20, 10, 10, 13, 13, 16, 16, 13, 10, 16, 10};
    }
    return r;
}

struct Emission {
    enum class Kind : uint8_t { Alert, Message, ScanReport };
    uint32_t start_ms = 0U;
    Kind kind = Kind::Alert;
    uint8_t msg_seq = 0U;
    AlertState state = AlertState::Idle;
    AlertClass cls = AlertClass::None;
    bool knock = false;
    bool isAlert() const noexcept { return kind == Kind::Alert; }
};

class ProbeSim {
public:
    bool present = false;          // quelqu'un devant le radar
    uint32_t knock_at_ms = kNever; // premier coup
    uint32_t knock_every_ms = 0U;  // puis coups réguliers (0 : un seul)

    uint32_t now() const noexcept { return now_; }
    size_t count() const noexcept { return count_; }
    const Emission& at(size_t i) const noexcept { return log_[i]; }
    const Emission& last() const noexcept { return log_[count_ - 1U]; }
    const TacticalTxQueue& messages() const noexcept { return msg_tx_; }

    void runTo(uint32_t until_ms) noexcept {
        while (now_ < until_ms) {
            step();
        }
    }
    /// Avance jusqu'au prochain départ (borne : 10 s).
    void runToNextEmission() noexcept {
        const size_t before = count_;
        const uint32_t limit = now_ + 10000U;
        while (count_ == before && now_ < limit) {
            step();
        }
    }

    /// Ligne « MSG:… » du téléphone : texte de `text_len` octets.
    bool sendMessage(uint8_t msg_seq, size_t text_len) noexcept {
        TacticalMsgFrame m{};
        m.node_id = 1U;
        m.msg_seq = msg_seq;
        m.text_len = static_cast<uint8_t>(text_len);
        memset(m.text.data(), 'a', text_len);
        std::array<uint8_t, bs::core::kTacticalMsgMaxSize> wire{};
        size_t len = 0U;
        return bs::core::encodeTacticalMsg(m, wire.data(), wire.size(), len) ==
                   bs::core::TacticalMsgStatus::Ok &&
               msg_tx_.push(wire.data(), len, now_);
    }
    /// Bilan FE 4F (16 octets) d'un balayage RF.
    bool sendScanReport() noexcept {
        const std::array<uint8_t, 16U> wire{};
        return scan_tx_.push(wire.data(), wire.size(), now_);
    }

private:
    void step() noexcept {
        ++now_;
        if (now_ % 100U == 0U) {
            engine_.feedRadarReading(radarReading(now_, present), now_);
        }
        if (now_ % 10U == 0U) {
            engine_.feedImuAccel(0, 0, 1000, now_);
            engine_.feedImuGyro(0, 0, 0, now_);
        }
        if (now_ % 32U == 0U) {
            const bool knock = now_ >= knock_at_ms;
            engine_.feedPiezoLevel(1890U);
            engine_.feedPiezoPeak(knock ? 1500U : 108U, now_);
            if (knock) {
                knock_at_ms = (knock_every_ms == 0U) ? kNever : now_ + knock_every_ms;
            }
        }
        if (tx_ && now_ >= tx_end_ms_) {
            tx_ = false;
            turns_.noteTxDone(now_);
        }
        AlertFrameV2 frame{};
        if (engine_.poll(now_, frame)) {
            arbiter_.queueAlert(frame, has_pending_);
            pending_ = frame;
            pending_ms_ = now_;
            has_pending_ = true;
        }
        serviceLora();
    }

    bool mayTransmit() noexcept {
        return !tx_ && turns_.timingAllows(now_, false) && turns_.channelAllows(false, now_);
    }

    void startTx(size_t len) noexcept {
        tx_ = true;
        tx_end_ms_ = now_ + airtimeMs(len);
        turns_.noteTxStarted();
        if (count_ < log_.size()) {
            ++count_;
        }
    }

    void serviceLora() noexcept {
        if (has_pending_ && (now_ - pending_ms_) > bs::hw::kLoraPendingTtlMs) {
            has_pending_ = false;
            turns_.idle();
            return;
        }
        size_t len = 0U;
        TacticalTxQueue* queue = &msg_tx_;
        const uint8_t* msg = msg_tx_.due(now_, len);
        if (msg == nullptr) {
            queue = &scan_tx_;
            msg = scan_tx_.due(now_, len);
        }
        const bool msg_waiting = (msg != nullptr);
        switch (arbiter_.next(has_pending_, msg_waiting)) {
            case Turn::Alert:
                if (mayTransmit()) {
                    has_pending_ = false;
                    startTx(bs::core::kAlertFrameSize);
                    log_[count_ - 1U] = {now_,
                                         Emission::Kind::Alert,
                                         0U,
                                         static_cast<AlertState>(pending_.tinyml_state),
                                         static_cast<AlertClass>(pending_.tinyml_class),
                                         (pending_.flags & bs::core::kAlertFlagPiezoShock) != 0U};
                    arbiter_.noteAlertSent(msg_waiting);
                    engine_.notifyTxStarted(now_);
                }
                break;
            case Turn::Message:
                if (mayTransmit()) {
                    const bool scan = (queue == &scan_tx_);
                    const uint8_t msg_seq = scan ? static_cast<uint8_t>(0U) : msg[3];
                    startTx(len);
                    log_[count_ - 1U] = {now_, scan ? Emission::Kind::ScanReport : Emission::Kind::Message,
                                         msg_seq, AlertState::Idle, AlertClass::None, false};
                    queue->markSent(now_);
                    arbiter_.noteMessageSent();
                }
                break;
            case Turn::None:
                turns_.idle();
                break;
        }
    }

    ProbeEngine engine_{1U};
    TacticalTxQueue msg_tx_{bs::hw::kTacticalRepeatMs, bs::hw::kTacticalTtlMs};
    TacticalTxQueue scan_tx_{bs::hw::kRfScanResultRepeatMs, bs::hw::kTacticalTtlMs};
    LoraTurnTaking turns_{
        LoraTurnTaking::Config{bs::hw::kLoraListenAfterTxMs, bs::hw::kLoraRxGuardMaxMs, 0U, 0U}};
    LoraTxArbiter arbiter_{};
    AlertFrameV2 pending_{};
    std::array<Emission, 160U> log_{};
    size_t count_ = 0U;
    uint32_t now_ = 0U;
    uint32_t pending_ms_ = 0U;
    uint32_t tx_end_ms_ = 0U;
    bool has_pending_ = false;
    bool tx_ = false;
};

struct Tally {
    int alerts = 0;
    int others = 0;             // messages et bilans
    int others_in_a_row = 0;    // plus longue suite sans Trame
    int alerts_between = 0;     // plus longue suite de Trames entre deux messages
    uint32_t alert_gap_ms = 0U; // plus grand écart entre deux Trames
};

Tally tally(const ProbeSim& sim, size_t from) noexcept {
    Tally t{};
    int run_others = 0;
    int run_alerts = 0;
    uint32_t last_alert_ms = 0U;
    for (size_t i = from; i < sim.count(); ++i) {
        const Emission& e = sim.at(i);
        if (e.isAlert()) {
            ++t.alerts;
            ++run_alerts;
            run_others = 0;
            if (last_alert_ms != 0U && (e.start_ms - last_alert_ms) > t.alert_gap_ms) {
                t.alert_gap_ms = e.start_ms - last_alert_ms;
            }
            last_alert_ms = e.start_ms;
        } else {
            if (t.others > 0 && run_alerts > t.alerts_between) {
                t.alerts_between = run_alerts;
            }
            ++t.others;
            ++run_others;
            run_alerts = 0;
            if (run_others > t.others_in_a_row) {
                t.others_in_a_row = run_others;
            }
        }
    }
    return t;
}

// Défaut du 2026-12-27 : devant le radar, aucun message du Moto n'arrivait au QG.
void test_message_leaves_during_continuous_alert(bs::test::SuiteContext& ctx) {
    const size_t lengths[] = {1U, 20U, 48U};
    for (const size_t text_len : lengths) {
        for (uint32_t phase = 0U; phase < kAlertSlotMs; phase += 9U) {
            ProbeSim sim;
            sim.present = true;
            sim.runTo(5000U + phase);
            BS_TEST_CHECK(ctx, sim.last().state == AlertState::Confirmed);
            const size_t from = sim.count() - 1U;
            const uint32_t asked = sim.now();
            BS_TEST_CHECK(ctx, sim.sendMessage(7U, text_len));
            sim.runTo(asked + 8000U);

            uint32_t copies[3] = {};
            int n = 0;
            for (size_t i = from; i < sim.count(); ++i) {
                if (sim.at(i).isAlert()) {
                    continue;
                }
                BS_TEST_CHECK(ctx, n < 2 && sim.at(i).msg_seq == 7U);
                copies[n++] = sim.at(i).start_ms;
                // Juste après une Trame : la radio n'a pas attendu.
                BS_TEST_CHECK(ctx, sim.at(i - 1U).isAlert());
                BS_TEST_CHECK(ctx, sim.at(i).start_ms - sim.at(i - 1U).start_ms == kAlertSlotMs);
            }
            BS_TEST_CHECK(ctx, n == 2);
            BS_TEST_CHECK(ctx, copies[0] - asked <= kAlertSlotMs);
            BS_TEST_CHECK(ctx, copies[1] - copies[0] <= kAlertGapMaxMs);
            BS_TEST_CHECK(ctx, copies[1] - copies[0] < kStationDedupMs);
            BS_TEST_CHECK(ctx, tally(sim, from).alert_gap_ms <= kAlertGapMaxMs);
            BS_TEST_CHECK(ctx, sim.messages().empty() && sim.messages().expired() == 0U);
        }
    }
}

// Un message qui attend ne retarde pas une alerte qui commence : même instant de départ
// qu'en son absence.
void test_new_alert_overtakes_waiting_message(bs::test::SuiteContext& ctx) {
    for (uint32_t asked_after = 1U; asked_after < kAlertSlotMs; asked_after += 31U) {
        uint32_t confirmed_ms[2] = {};
        for (int with_message = 0; with_message < 2; ++with_message) {
            ProbeSim sim;
            sim.runTo(3000U);
            sim.runToNextEmission(); // battement au repos : la radio est prise pour 621 ms
            BS_TEST_CHECK(ctx, sim.last().state == AlertState::Idle);
            const uint32_t beat = sim.now();
            sim.present = true;
            sim.runTo(beat + asked_after);
            if (with_message != 0) {
                BS_TEST_CHECK(ctx, sim.sendMessage(9U, 48U));
            }
            sim.runToNextEmission();
            BS_TEST_CHECK(ctx, sim.last().isAlert() && sim.last().state == AlertState::Confirmed);
            confirmed_ms[with_message] = sim.now();
            if (with_message != 0) { // puis le message, dès que l'alerte est partie
                sim.runToNextEmission();
                BS_TEST_CHECK(ctx, sim.last().kind == Emission::Kind::Message);
                BS_TEST_CHECK(ctx, sim.now() - confirmed_ms[1] == kAlertSlotMs);
            }
        }
        BS_TEST_CHECK(ctx, confirmed_ms[0] == confirmed_ms[1]);
    }

    // Message déjà sur l'air : l'alerte part dès la fin de son écoute, avant la répétition.
    ProbeSim sim;
    sim.runTo(3000U);
    sim.runToNextEmission();
    sim.runTo(sim.now() + 700U);
    sim.present = true;
    BS_TEST_CHECK(ctx, sim.sendMessage(9U, 48U));
    sim.runToNextEmission();
    BS_TEST_CHECK(ctx, sim.last().kind == Emission::Kind::Message);
    const uint32_t on_air = sim.now();
    sim.runToNextEmission();
    BS_TEST_CHECK(ctx, sim.last().isAlert() && sim.last().state == AlertState::Confirmed);
    BS_TEST_CHECK(ctx, sim.now() - on_air == kMessageSlotMaxMs);
}

// En pleine alerte de présence, un coup garde sa place devant un message en attente.
void test_knock_overtakes_waiting_message(bs::test::SuiteContext& ctx) {
    uint32_t knock_ms[2] = {};
    for (int with_message = 0; with_message < 2; ++with_message) {
        ProbeSim sim;
        sim.present = true;
        sim.runTo(5000U);
        sim.runToNextEmission();
        const uint32_t alert = sim.now();
        sim.knock_at_ms = alert + 50U;
        sim.runTo(alert + 200U);
        if (with_message != 0) {
            BS_TEST_CHECK(ctx, sim.sendMessage(5U, 20U));
        }
        sim.runToNextEmission();
        BS_TEST_CHECK(ctx, sim.last().isAlert() && sim.last().knock);
        knock_ms[with_message] = sim.now();
        if (with_message != 0) {
            sim.runToNextEmission();
            BS_TEST_CHECK(ctx, sim.last().kind == Emission::Kind::Message);
        }
    }
    BS_TEST_CHECK(ctx, knock_ms[0] == knock_ms[1]);

    // Double coup confirmé pendant l'alerte de présence, messages en file : annoncé sans
    // attendre plus d'un message déjà sur l'air.
    uint32_t double_ms[2] = {};
    for (int with_message = 0; with_message < 2; ++with_message) {
        ProbeSim sim;
        sim.present = true;
        sim.runTo(5000U);
        sim.knock_at_ms = 5000U;
        sim.knock_every_ms = 700U;
        sim.runTo(5800U);
        sim.knock_every_ms = 0U;
        sim.knock_at_ms = kNever;
        while (sim.last().cls != AlertClass::StructuralKnock && sim.now() < 12000U) {
            if (with_message != 0) {
                (void)sim.sendMessage(6U, 48U);
            }
            sim.runTo(sim.now() + 1U);
        }
        BS_TEST_CHECK(ctx, sim.last().state == AlertState::Confirmed);
        double_ms[with_message] = sim.now();
    }
    BS_TEST_CHECK(ctx, double_ms[1] <= double_ms[0] + kMessageSlotMaxMs);
}

// Coup isolé pendant qu'un message occupe la radio : la Trame qui le porte est remplacée avant
// de partir, mais le QG reçoit le coup, une seule fois.
void test_knock_during_message_reaches_hq(bs::test::SuiteContext& ctx) {
    for (uint32_t delay = 1U; delay < 2U * kAlertGapMaxMs; delay += 23U) {
        ProbeSim sim;
        sim.present = true;
        sim.runTo(5000U);
        const size_t from = sim.count();
        BS_TEST_CHECK(ctx, sim.sendMessage(8U, 48U));
        const uint32_t knock_ms = sim.now() + delay;
        sim.knock_at_ms = knock_ms;
        sim.runTo(knock_ms + 5000U);
        int knocks = 0;
        for (size_t i = from; i < sim.count(); ++i) {
            if (sim.at(i).knock) {
                ++knocks;
                BS_TEST_CHECK(ctx, sim.at(i).start_ms - knock_ms <= kAlertGapMaxMs);
            }
        }
        BS_TEST_CHECK(ctx, knocks == 1);
        BS_TEST_CHECK(ctx, tally(sim, from).others == 2); // le message est bien parti
    }
}

// Au repos : départ dès que la radio est libre, seconde copie, battements conservés.
void test_message_at_rest(bs::test::SuiteContext& ctx) {
    for (uint32_t phase = 0U; phase < bs::hw::kLoraHeartbeatMs; phase += 37U) {
        ProbeSim sim;
        sim.runTo(5000U);
        sim.runToNextEmission();
        const size_t from = sim.count() - 1U;
        const uint32_t beat = sim.now();
        sim.runTo(beat + phase);
        BS_TEST_CHECK(ctx, sim.sendMessage(3U, 15U));
        const uint32_t asked = sim.now();
        sim.runTo(asked + 10000U);
        const Tally t = tally(sim, from);
        BS_TEST_CHECK(ctx, t.others == 2);
        BS_TEST_CHECK(ctx, t.alert_gap_ms <= bs::hw::kLoraHeartbeatMs + kMessageSlotMaxMs);
        size_t first = from;
        while (sim.at(first).isAlert()) {
            ++first;
        }
        const uint32_t radio_free = (phase < kAlertSlotMs) ? beat + kAlertSlotMs : asked + 1U;
        BS_TEST_CHECK(ctx, sim.at(first).start_ms == radio_free);
    }
}

// File remplie sans relâche pendant 30 s d'alerte : une Trame sur deux émissions, et jamais
// plus de 1,53 s entre deux Trames.
void test_message_burst_spares_alerts(bs::test::SuiteContext& ctx) {
    ProbeSim sim;
    sim.present = true;
    sim.runTo(5000U);
    const size_t from = sim.count();
    uint8_t seq = 0U;
    while (sim.now() < 35000U) {
        if (sim.sendMessage(seq, 48U)) {
            ++seq;
        }
        sim.runTo(sim.now() + 1U);
    }
    const Tally t = tally(sim, from);
    BS_TEST_CHECK(ctx, t.others_in_a_row == 1);
    BS_TEST_CHECK(ctx, t.alerts + 1 >= t.others && t.alerts >= 19);
    BS_TEST_CHECK(ctx, t.alert_gap_ms <= kAlertGapMaxMs);

    // Rythme du Moto (un message toutes les 3 s au plus) : aucun n'est perdu.
    ProbeSim moto;
    moto.present = true;
    moto.runTo(5000U);
    std::array<bool, 8U> seen{};
    for (uint8_t i = 0U; i < seen.size(); ++i) {
        BS_TEST_CHECK(ctx, moto.sendMessage(i, 48U));
        moto.runTo(moto.now() + 3000U);
    }
    moto.runTo(moto.now() + 8000U);
    for (size_t i = 0U; i < moto.count(); ++i) {
        if (!moto.at(i).isAlert()) {
            seen[moto.at(i).msg_seq] = true;
        }
    }
    for (const bool received : seen) {
        BS_TEST_CHECK(ctx, received);
    }
    BS_TEST_CHECK(ctx, moto.messages().expired() == 0U && moto.messages().dropped() == 0U);
}

// Des coups sans fin (chaque Trame en porte un), avec ou sans présence, ne retiennent pas les
// messages : la file pleine part avant d'expirer.
void test_endless_knocks_spare_messages(bs::test::SuiteContext& ctx) {
    for (int present = 0; present < 2; ++present) {
        ProbeSim sim;
        sim.present = (present != 0);
        sim.knock_at_ms = 1000U;
        sim.knock_every_ms = 300U;
        sim.runTo(8000U);
        const size_t from = sim.count();
        BS_TEST_CHECK(ctx, sim.last().knock);
        BS_TEST_CHECK(ctx, sim.sendMessage(1U, 48U) && sim.sendMessage(2U, 48U));
        sim.runTo(8000U + bs::hw::kTacticalTtlMs);
        const Tally t = tally(sim, from);
        BS_TEST_CHECK(ctx, t.others == 4);
        BS_TEST_CHECK(ctx, t.alerts_between == LoraTxArbiter::kMaxOvertakes);
        BS_TEST_CHECK(ctx, sim.messages().empty() && sim.messages().expired() == 0U);
    }
}

// Le 2026-12-26, la seconde copie d'un bilan RF est arrivée 5,6 s après la première : la
// Station l'a compté deux fois.
void test_scan_report_copies_within_station_dedup(bs::test::SuiteContext& ctx) {
    for (int with_message = 0; with_message < 2; ++with_message) {
        ProbeSim sim;
        sim.present = true;
        sim.runTo(5000U);
        const size_t from = sim.count();
        BS_TEST_CHECK(ctx, sim.sendScanReport());
        if (with_message != 0) {
            BS_TEST_CHECK(ctx, sim.sendMessage(4U, 48U));
        }
        sim.runTo(16000U);
        uint32_t copies[2] = {};
        int n = 0;
        for (size_t i = from; i < sim.count(); ++i) {
            if (sim.at(i).kind == Emission::Kind::ScanReport) {
                BS_TEST_CHECK(ctx, n < 2);
                copies[n++] = sim.at(i).start_ms;
            }
        }
        BS_TEST_CHECK(ctx, n == 2);
        BS_TEST_CHECK(ctx, copies[1] - copies[0] < kStationDedupMs);
    }
}

} // namespace

int run_lora_arbiter_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "arbiter_single_candidate", test_arbiter_single_candidate);
    bs::test::runTestCase(ctx, "arbiter_turns_alternate", test_arbiter_turns_alternate);
    bs::test::runTestCase(ctx, "arbiter_new_alert_or_knock_first",
                          test_arbiter_new_alert_or_knock_first);
    bs::test::runTestCase(ctx, "arbiter_overtakes_are_bounded", test_arbiter_overtakes_are_bounded);
    bs::test::runTestCase(ctx, "arbiter_replacement_keeps_knock",
                          test_arbiter_replacement_keeps_knock);
    bs::test::runTestCase(ctx, "message_leaves_during_continuous_alert",
                          test_message_leaves_during_continuous_alert);
    bs::test::runTestCase(ctx, "new_alert_overtakes_waiting_message",
                          test_new_alert_overtakes_waiting_message);
    bs::test::runTestCase(ctx, "knock_overtakes_waiting_message",
                          test_knock_overtakes_waiting_message);
    bs::test::runTestCase(ctx, "knock_during_message_reaches_hq",
                          test_knock_during_message_reaches_hq);
    bs::test::runTestCase(ctx, "message_at_rest", test_message_at_rest);
    bs::test::runTestCase(ctx, "message_burst_spares_alerts", test_message_burst_spares_alerts);
    bs::test::runTestCase(ctx, "endless_knocks_spare_messages", test_endless_knocks_spare_messages);
    bs::test::runTestCase(ctx, "scan_report_copies_within_station_dedup",
                          test_scan_report_copies_within_station_dedup);
    return ctx.failures;
}
