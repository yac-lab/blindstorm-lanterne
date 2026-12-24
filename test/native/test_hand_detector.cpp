// « Sonde en main » ou posée : seuil de 0,2 °/s, hystérésis, vibration des coups.
#include "core/hand_detector.h"
#include "gyro_captures.h"
#include "test_harness.h"

namespace {

using bs::core::HandDetector;
using bs::test::GyroBlock;
using bs::test::kBlockSamples;
using bs::test::kElbowsOnTable;

// Un bloc tourne de `step` / 655 °/s par rapport au précédent (5 échantillons x 131 LSB).
constexpr int32_t kAtThreshold = 131;    // 0,200 °/s : encore calme
constexpr int32_t kAboveThreshold = 132; // 0,2015 °/s
constexpr int32_t kKnockImpact = 2358;   // 3,6 °/s : maximum mesuré pendant un coup
constexpr int32_t kKnockTail = 472;      // 0,72 °/s : maximum mesuré 150 ms après un coup
constexpr int32_t kFirm = 1965;          // 3 °/s : la Sonde est manipulée

/// Détecteur nourri à 100 Hz, bloc par bloc.
struct Rig {
    HandDetector hand;
    uint32_t now_ms = 0U;
    int32_t x = 0;
    bool up = false;
    uint32_t changes = 0U; // nombre de changements de verdict

    void play(int32_t sx, int32_t sy, int32_t sz) {
        const bool before = hand.inHand();
        for (uint32_t i = 0U; i < kBlockSamples; ++i) {
            now_ms += 10U;
            (void)hand.feed(bs::test::blockSample(sx, i), bs::test::blockSample(sy, i),
                            bs::test::blockSample(sz, i), now_ms);
        }
        changes += (hand.inHand() != before) ? 1U : 0U;
    }
    void turn(int32_t step, uint32_t blocks) {
        for (uint32_t i = 0U; i < blocks; ++i) {
            up = !up;
            x += up ? step : -step;
            play(x, 0, 0);
        }
    }
    void calm(uint32_t blocks) {
        for (uint32_t i = 0U; i < blocks; ++i) {
            play(x, 0, 0);
        }
    }
    void putDown() { calm(21U); }
};

void test_hand_boot_needs_half_a_second_of_calm(bs::test::SuiteContext& ctx) {
    Rig r;
    BS_TEST_CHECK(ctx, r.hand.inHand()); // rien n'est encore prouvé
    r.calm(10U);                         // bloc de référence, puis 9 blocs calmes
    BS_TEST_CHECK(ctx, r.hand.inHand());
    r.calm(1U);
    BS_TEST_CHECK(ctx, !r.hand.inHand());
    r.hand.reset(); // reprise après un silence du capteur : à prouver de nouveau
    BS_TEST_CHECK(ctx, r.hand.inHand());

    Rig held; // démarrage en main : jamais « posée »
    held.turn(kAboveThreshold, 400U);
    BS_TEST_CHECK(ctx, held.hand.inHand() && held.changes == 0U);
}

void test_hand_threshold_and_hysteresis(bs::test::SuiteContext& ctx) {
    Rig r;
    r.putDown();
    r.turn(kAtThreshold, 400U); // pile au seuil pendant 20 s
    BS_TEST_CHECK(ctx, !r.hand.inHand());
    r.turn(kAboveThreshold, 11U);
    BS_TEST_CHECK(ctx, !r.hand.inHand());
    r.turn(kAboveThreshold, 1U); // 0,6 s juste au-dessus
    BS_TEST_CHECK(ctx, r.hand.inHand());
    r.turn(kAboveThreshold, 40U);
    r.calm(19U); // presque 1 s de calme : toujours en main
    BS_TEST_CHECK(ctx, r.hand.inHand());
    r.calm(1U);
    BS_TEST_CHECK(ctx, !r.hand.inHand());
}

void test_hand_hovering_at_threshold_never_flaps(bs::test::SuiteContext& ctx) {
    // Un bloc juste au-dessus, un bloc pile au seuil, pendant une minute : le verdict acquis
    // ne bouge pas, dans un sens comme dans l'autre.
    Rig r;
    r.putDown();
    r.changes = 0U;
    for (uint32_t i = 0U; i < 600U; ++i) {
        r.turn(kAboveThreshold, 1U);
        r.turn(kAtThreshold, 1U);
    }
    BS_TEST_CHECK(ctx, !r.hand.inHand() && r.changes == 0U);
    r.turn(kAboveThreshold, 12U);
    BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 1U);
    for (uint32_t i = 0U; i < 600U; ++i) {
        r.turn(kAboveThreshold, 1U);
        r.turn(kAtThreshold, 1U);
    }
    BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 1U);
}

void test_hand_elbows_on_table_capture(bs::test::SuiteContext& ctx) {
    // Cas limite réel : coudes posés, rotation autour de 0,2 °/s. Quel que soit l'instant où
    // la tenue commence, « en main » est acquis en 1,25 s et n'est plus jamais perdu.
    constexpr size_t kBlocks = sizeof(kElbowsOnTable) / sizeof(kElbowsOnTable[0]);
    for (size_t start = 0U; start + 40U <= kBlocks; ++start) {
        Rig r;
        r.putDown();
        r.changes = 0U;
        for (size_t i = start; i < kBlocks; ++i) {
            const GyroBlock& b = kElbowsOnTable[i];
            r.play(b.x, b.y, b.z);
            BS_TEST_CHECK(ctx, i < start + 25U || r.hand.inHand());
        }
        BS_TEST_CHECK(ctx, r.changes == 1U);
        r.putDown(); // reposée : 1 s de calme
        BS_TEST_CHECK(ctx, !r.hand.inHand());
    }
}

void test_hand_fast_knocks_are_not_a_hand(bs::test::SuiteContext& ctx) {
    // 4 coups par seconde pendant 10 s : la Sonde vibre sans arrêt mais reste posée. Sans les
    // fronts piézo, la même rotation serait une prise en main.
    const bool cases[2] = {true, false};
    for (const bool piezo : cases) {
        Rig r;
        r.putDown();
        r.changes = 0U;
        for (uint32_t i = 0U; i < 40U; ++i) {
            if (piezo) {
                r.hand.notePiezoFront(r.now_ms);
            }
            r.turn(kKnockImpact, 3U);
            r.turn(kKnockTail, 2U);
        }
        BS_TEST_CHECK(ctx, r.hand.inHand() == !piezo);
        BS_TEST_CHECK(ctx, r.changes == (piezo ? 0U : 1U));
    }
}

void test_hand_pick_up_after_a_shock_is_seen_quickly(bs::test::SuiteContext& ctx) {
    // Un vrai coup retombe en 150 ms ; une rotation franche au-delà est une prise en main,
    // même si le piézo rebondit pendant le choc.
    Rig r;
    r.putDown();
    const uint32_t shock_ms = r.now_ms;
    for (uint32_t i = 0U; i < 3U; ++i) {
        r.hand.notePiezoFront(r.now_ms); // rebonds à 0, 50 et 100 ms
        r.turn(kFirm, 1U);
    }
    BS_TEST_CHECK(ctx, !r.hand.inHand() && !r.hand.doubtful()); // peut encore être un coup
    r.turn(kFirm, 1U);
    BS_TEST_CHECK(ctx, !r.hand.inHand() && r.hand.doubtful());
    r.turn(kFirm, 2U);
    BS_TEST_CHECK(ctx, r.hand.inHand() && (r.now_ms - shock_ms) == 300U);
}

void test_hand_ignores_offset_and_survives_saturation(bs::test::SuiteContext& ctx) {
    Rig r; // décalage mesuré du capteur, avec une dérive de 0,1 °/s par seconde
    for (int32_t i = 0; i < 200; ++i) {
        r.play(5 * 403 + 3 * i, 5 * 144 - 3 * i, 5 * -68);
    }
    BS_TEST_CHECK(ctx, !r.hand.inHand() && r.changes == 1U);
    for (int32_t i = 0; i < 40; ++i) { // butées opposées sur les trois axes
        const int32_t rail = (i % 2 == 0) ? 5 * 32767 : 5 * -32768;
        r.play(rail, rail, -rail - 5);
    }
    BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 2U);
}

} // namespace

int run_hand_detector_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "hand_boot_needs_half_a_second_of_calm",
                          test_hand_boot_needs_half_a_second_of_calm);
    bs::test::runTestCase(ctx, "hand_threshold_and_hysteresis", test_hand_threshold_and_hysteresis);
    bs::test::runTestCase(ctx, "hand_hovering_at_threshold_never_flaps",
                          test_hand_hovering_at_threshold_never_flaps);
    bs::test::runTestCase(ctx, "hand_elbows_on_table_capture", test_hand_elbows_on_table_capture);
    bs::test::runTestCase(ctx, "hand_fast_knocks_are_not_a_hand",
                          test_hand_fast_knocks_are_not_a_hand);
    bs::test::runTestCase(ctx, "hand_pick_up_after_a_shock_is_seen_quickly",
                          test_hand_pick_up_after_a_shock_is_seen_quickly);
    bs::test::runTestCase(ctx, "hand_ignores_offset_and_survives_saturation",
                          test_hand_ignores_offset_and_survives_saturation);
    return ctx.failures;
}
