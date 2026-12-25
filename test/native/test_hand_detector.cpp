// « Sonde en main » ou posée : 1° d'écart pour une prise en main, 1 s de calme pour la pose.
#include "core/hand_detector.h"
#include "gyro_captures.h"
#include "test_harness.h"

namespace {

using bs::core::HandDetector;
using bs::test::GyroBlock;
using bs::test::kBlockSamples;

// Sommes d'un bloc (5 échantillons x 131 LSB) : 655 par °/s. Un bloc à 20 °/s parcourt 1°.
constexpr int32_t kCalm = 131;    // variation de 0,200 °/s d'un bloc à l'autre : encore calme
constexpr int32_t kNotCalm = 132; // 0,2015 °/s
constexpr int32_t kOneDegree = 13100;

/// Détecteur nourri bloc par bloc.
struct Rig {
    HandDetector hand;
    int32_t x = 0;
    bool up = false;
    uint32_t changes = 0U; // nombre de changements de verdict

    void play(int32_t sx, int32_t sy, int32_t sz) {
        const bool before = hand.inHand();
        for (uint32_t i = 0U; i < kBlockSamples; ++i) {
            (void)hand.feed(bs::test::blockSample(sx, i), bs::test::blockSample(sy, i),
                            bs::test::blockSample(sz, i));
        }
        changes += (hand.inHand() != before) ? 1U : 0U;
    }
    void play(const GyroBlock* blocks, size_t count) {
        for (size_t i = 0U; i < count; ++i) {
            play(blocks[i].x, blocks[i].y, blocks[i].z);
        }
    }
    /// La rotation varie de `step` à chaque bloc, sans quitter sa position.
    void shake(int32_t step, uint32_t blocks) {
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
    void putDown() {
        calm(21U);
        changes = 0U;
    }
};

template <size_t N>
constexpr size_t countOf(const GyroBlock (&)[N]) noexcept {
    return N;
}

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
    held.shake(kNotCalm, 400U);
    BS_TEST_CHECK(ctx, held.hand.inHand() && held.changes == 0U);
}

void test_hand_put_down_needs_one_second_of_calm(bs::test::SuiteContext& ctx) {
    Rig r;
    r.shake(kNotCalm, 400U); // tenue immobile pendant 20 s, juste au-dessus du seuil
    r.calm(19U);
    BS_TEST_CHECK(ctx, r.hand.inHand());
    r.shake(kNotCalm, 1U); // un seul bloc agité retarde la pose de deux blocs
    r.shake(kCalm, 1U);
    BS_TEST_CHECK(ctx, r.hand.inHand());
    r.shake(kCalm, 1U); // pile au seuil : encore calme
    BS_TEST_CHECK(ctx, !r.hand.inHand() && r.changes == 1U);

    // Un bloc calme sur deux pendant une minute : le verdict acquis ne bouge pas.
    Rig hover;
    for (uint32_t i = 0U; i < 600U; ++i) {
        hover.shake(kNotCalm, 1U);
        hover.shake(kCalm, 1U);
    }
    BS_TEST_CHECK(ctx, hover.hand.inHand() && hover.changes == 0U);
}

void test_hand_one_degree_is_the_limit(bs::test::SuiteContext& ctx) {
    struct Turn {
        int32_t x, y, z;
        bool doubtful, in_hand;
    };
    constexpr int32_t kHalf = kOneDegree / 2;
    // Un seul bloc : l'angle parcouru vaut exactement sa somme, tous axes confondus.
    const Turn turns[7] = {{kHalf, 0, 0, false, false},
                           {-kHalf - 1, 0, 0, true, false},
                           {0, kOneDegree, 0, true, false},
                           {0, -kOneDegree - 1, 0, true, true},
                           {0, 0, kOneDegree + 1, true, true}, // à plat sur la table : visible aussi
                           {7563, 7563, -7563, true, false},
                           {7564, 7564, -7564, true, true}};
    for (const Turn& turn : turns) {
        Rig r;
        r.putDown();
        r.play(turn.x, turn.y, turn.z);
        BS_TEST_CHECK(ctx, r.hand.inHand() == turn.in_hand);
        BS_TEST_CHECK(ctx, r.hand.doubtful() == turn.doubtful);
    }
    // Une table qui penche de 0,9° puis revient : jamais une prise en main.
    Rig table;
    table.putDown();
    for (uint32_t i = 0U; i < 200U; ++i) {
        table.play((i % 20U < 10U) ? 1180 : -1180, 0, 0);
    }
    BS_TEST_CHECK(ctx, table.changes == 0U);
}

void test_hand_strong_knocks_are_not_a_hand(bs::test::SuiteContext& ctx) {
    // Doubles coups réels, seuls puis enchaînés sans aucun répit pendant 15 s.
    struct Capture {
        const GyroBlock* blocks;
        size_t count;
        size_t shaking; // fin des secousses fortes
    };
    const Capture captures[2] = {
        {bs::test::kStrongDoubleKnock, countOf(bs::test::kStrongDoubleKnock), 24U},
        {bs::test::kFastestSpin, countOf(bs::test::kFastestSpin), 20U}};
    for (const Capture& c : captures) {
        Rig once;
        once.putDown();
        once.play(c.blocks, c.count);
        once.calm(20U);
        BS_TEST_CHECK(ctx, once.changes == 0U && !once.hand.doubtful());
        Rig nonstop;
        nonstop.putDown();
        for (size_t played = 0U; played < 300U; played += c.shaking) {
            nonstop.play(c.blocks, c.shaking);
        }
        BS_TEST_CHECK(ctx, nonstop.changes == 0U);
    }
}

void test_hand_real_pick_ups_then_held_still(bs::test::SuiteContext& ctx) {
    // Deux levers réels, l'un lent, l'autre brusque ; puis tenue coudes sur la table, autour de
    // 0,2 °/s : « en main » n'est jamais perdu avant la pose.
    struct Capture {
        const GyroBlock* blocks;
        size_t count;
    };
    const Capture lifts[2] = {
        {bs::test::kSlowPickUp, countOf(bs::test::kSlowPickUp)},
        {bs::test::kPickUpWithContacts, countOf(bs::test::kPickUpWithContacts)}};
    for (const Capture& c : lifts) {
        Rig r;
        r.putDown();
        r.play(c.blocks, c.count);
        BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 1U);
        for (uint32_t i = 0U; i < 12U; ++i) { // une minute
            r.play(bs::test::kElbowsOnTable, countOf(bs::test::kElbowsOnTable));
        }
        BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 1U);
        r.putDown();
        BS_TEST_CHECK(ctx, !r.hand.inHand());
    }
}

void test_hand_slow_lift_is_seen_within_a_second(bs::test::SuiteContext& ctx) {
    // Lever lent, 1,5 °/s, avec le léger tremblement d'une main : le doute dès 0,5°, puis le
    // verdict. Le repère du repos ne suit pas une main qui tourne.
    Rig r;
    r.putDown();
    for (int32_t i = 0; i < 20; ++i) {
        r.play(0, 983 + ((i % 2 == 0) ? 66 : -66), 0);
        BS_TEST_CHECK(ctx, i != 9 || (r.hand.doubtful() && !r.hand.inHand()));
    }
    BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 1U);
}

void test_hand_ignores_offset_and_survives_saturation(bs::test::SuiteContext& ctx) {
    Rig r; // décalage mesuré du capteur, avec une dérive de 0,1 °/s par seconde
    for (int32_t i = 0; i < 1200; ++i) {
        r.play(5 * 403 + 3 * i, 5 * 144 - 3 * i, 5 * -68);
    }
    BS_TEST_CHECK(ctx, !r.hand.inHand() && !r.hand.doubtful() && r.changes == 1U);
    for (int32_t i = 0; i < 40; ++i) { // butées opposées sur les trois axes
        const int32_t rail = (i % 2 == 0) ? 5 * 32767 : 5 * -32768;
        r.play(rail, rail, -rail - 5);
    }
    BS_TEST_CHECK(ctx, r.hand.inHand() && r.changes == 2U);
    // Démarrage en pleine rotation, à 200 °/s : le repère du repos est réappris à la pose.
    Rig spun;
    for (int32_t i = 0; i < 10; ++i) {
        spun.play(5 * 26200 - 1000 * i, 0, 0);
    }
    spun.putDown();
    spun.calm(200U);
    BS_TEST_CHECK(ctx, !spun.hand.inHand() && spun.changes == 0U && !spun.hand.doubtful());
}

} // namespace

int run_hand_detector_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "hand_boot_needs_half_a_second_of_calm",
                          test_hand_boot_needs_half_a_second_of_calm);
    bs::test::runTestCase(ctx, "hand_put_down_needs_one_second_of_calm",
                          test_hand_put_down_needs_one_second_of_calm);
    bs::test::runTestCase(ctx, "hand_one_degree_is_the_limit", test_hand_one_degree_is_the_limit);
    bs::test::runTestCase(ctx, "hand_strong_knocks_are_not_a_hand",
                          test_hand_strong_knocks_are_not_a_hand);
    bs::test::runTestCase(ctx, "hand_real_pick_ups_then_held_still",
                          test_hand_real_pick_ups_then_held_still);
    bs::test::runTestCase(ctx, "hand_slow_lift_is_seen_within_a_second",
                          test_hand_slow_lift_is_seen_within_a_second);
    bs::test::runTestCase(ctx, "hand_ignores_offset_and_survives_saturation",
                          test_hand_ignores_offset_and_survives_saturation);
    return ctx.failures;
}
