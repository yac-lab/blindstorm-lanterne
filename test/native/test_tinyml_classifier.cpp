#include <stdio.h>
#include <stdlib.h>

#include "core/tinyml_classifier.h"
#include "test_harness.h"

namespace {

using bs::core::classifyRadarFeatures;
using bs::core::classifyRadarReading;
using bs::core::kLd2420GateCount;
using bs::core::RadarClass;
using bs::core::RadarReading;

using Gates = std::array<uint16_t, kLd2420GateCount>;

// Trames réelles de data/radar_bench/ (une par feuille et par capture).
struct RealFrame {
    uint16_t dist_cm;
    Gates gates;
    RadarClass expected;
    uint8_t confidence_pct;
};

constexpr RealFrame kRealFrames[] = {
    {47U, {14402, 53672, 29665, 205, 464, 130, 100, 74, 40, 29, 20, 25, 13, 16, 18, 13},
     RadarClass::Static, 99U},   // static.csv @15884204 (feuille 3)
    {94U, {30413, 56394, 44305, 265, 233, 45, 100, 25, 13, 13, 10, 13, 10, 20, 8, 13},
     RadarClass::Dynamic, 100U}, // dynamic.csv @16012002 (feuille 4)
    {48U, {61714, 34792, 13010, 785, 549, 58, 90, 34, 20, 45, 17, 26, 13, 18, 25, 25},
     RadarClass::Dynamic, 67U},  // dynamic.csv @16005031 (feuille 6)
    {90U, {11773, 18845, 35730, 1429, 481, 130, 205, 81, 29, 29, 26, 20, 18, 13, 17, 13},
     RadarClass::Dynamic, 98U},  // dynamic.csv @16005981 (feuille 7)
    {105U, {14485, 3940, 58, 10, 10, 20, 10, 10, 13, 13, 16, 16, 13, 10, 16, 10},
     RadarClass::Absent, 100U},  // absent.csv @15790943 (feuille 9)
    {105U, {16490, 42041, 37322, 2305, 449, 146, 137, 82, 50, 18, 26, 25, 17, 20, 13, 13},
     RadarClass::Dynamic, 100U}, // dynamic.csv @16006615 (feuille 10)
};

void test_tinyml_real_frames_per_leaf(bs::test::SuiteContext& ctx) {
    for (const RealFrame& f : kRealFrames) {
        const auto r = classifyRadarFeatures(f.dist_cm, f.gates);
        BS_TEST_CHECK(ctx, r.valid);
        BS_TEST_CHECK(ctx, r.cls == f.expected);
        BS_TEST_CHECK(ctx, r.confidence_pct == f.confidence_pct);
    }
}

void test_tinyml_threshold_boundaries(bs::test::SuiteContext& ctx) {
    Gates g{};
    g[3] = 292U;
    BS_TEST_CHECK(ctx, classifyRadarFeatures(88U, g).cls == RadarClass::Static);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(89U, g).cls == RadarClass::Dynamic);
    g[3] = 293U;
    BS_TEST_CHECK(ctx, classifyRadarFeatures(83U, g).confidence_pct == 67U);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(84U, g).confidence_pct == 98U);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(104U, g).cls == RadarClass::Dynamic);
    g[2] = 6752U;
    BS_TEST_CHECK(ctx, classifyRadarFeatures(104U, g).cls == RadarClass::Dynamic);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(105U, g).cls == RadarClass::Absent);
    g[2] = 6753U;
    BS_TEST_CHECK(ctx, classifyRadarFeatures(105U, g).cls == RadarClass::Dynamic);
}

void test_tinyml_extremes_and_determinism(bs::test::SuiteContext& ctx) {
    Gates zeros{};
    Gates maxed{};
    maxed.fill(0xFFFFU);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(0U, zeros).cls == RadarClass::Static);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(0xFFFFU, zeros).cls == RadarClass::Absent);
    BS_TEST_CHECK(ctx, classifyRadarFeatures(0xFFFFU, maxed).cls == RadarClass::Dynamic);
    const auto a = classifyRadarFeatures(60U, maxed);
    const auto b = classifyRadarFeatures(60U, maxed);
    BS_TEST_CHECK(ctx, a.cls == b.cls && a.confidence_pct == b.confidence_pct);
}

void test_tinyml_reading_requires_gate_energies(bs::test::SuiteContext& ctx) {
    RadarReading r{};
    r.distance_cm = 47U;
    r.has_gate_energies = false;
    BS_TEST_CHECK(ctx, !classifyRadarReading(r).valid);
    r.has_gate_energies = true;
    r.gate_energies = kRealFrames[0].gates;
    const auto res = classifyRadarReading(r);
    BS_TEST_CHECK(ctx, res.valid && res.cls == RadarClass::Static);
}

// Rejoue les 571 trames des CSV si le test est lancé depuis la racine du dépôt.
// Résultat attendu : 541/571 (94,75 %) — identique à la ré-substitution scikit-learn.
void test_tinyml_replay_radar_bench(bs::test::SuiteContext& ctx) {
    const char* const names[3] = {"absent", "static", "dynamic"};
    const RadarClass labels[3] = {RadarClass::Absent, RadarClass::Static, RadarClass::Dynamic};
    const int expected_rows[3] = {191, 190, 190};
    int total = 0;
    int correct = 0;
    for (int c = 0; c < 3; ++c) {
        char path[64];
        snprintf(path, sizeof(path), "data/radar_bench/%s.csv", names[c]);
        FILE* fp = fopen(path, "r");
        if (fp == nullptr) {
            printf("[SKIP] %s introuvable (lancer depuis la racine du dépôt)\n", path);
            return;
        }
        char line[256];
        bool header = true;
        int rows = 0;
        while (fgets(line, sizeof(line), fp) != nullptr) {
            if (header) {
                header = false;
                continue;
            }
            long v[21] = {};
            char* p = line;
            int n = 0;
            while (n < 21) {
                char* end = nullptr;
                v[n] = strtol(p, &end, 10);
                if (end == p) {
                    break;
                }
                ++n;
                if (*end != ',') {
                    break;
                }
                p = end + 1;
            }
            if (n < 21) {
                continue;
            }
            Gates g{};
            for (size_t i = 0U; i < kLd2420GateCount; ++i) {
                g[i] = static_cast<uint16_t>(v[5U + i]);
            }
            const auto r = classifyRadarFeatures(static_cast<uint16_t>(v[3]), g);
            ++rows;
            ++total;
            if (r.cls == labels[c]) {
                ++correct;
            }
        }
        fclose(fp);
        BS_TEST_CHECK(ctx, rows == expected_rows[c]);
    }
    BS_TEST_CHECK(ctx, total == 571);
    BS_TEST_CHECK(ctx, correct * 100 >= total * 93); // >= 93 % (CV 93,17 %)
    BS_TEST_CHECK(ctx, correct == 541);
}

} // namespace

int run_tinyml_classifier_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "tinyml_real_frames_per_leaf", test_tinyml_real_frames_per_leaf);
    bs::test::runTestCase(ctx, "tinyml_threshold_boundaries", test_tinyml_threshold_boundaries);
    bs::test::runTestCase(ctx, "tinyml_extremes_and_determinism", test_tinyml_extremes_and_determinism);
    bs::test::runTestCase(ctx, "tinyml_reading_requires_gate_energies",
                          test_tinyml_reading_requires_gate_energies);
    bs::test::runTestCase(ctx, "tinyml_replay_radar_bench", test_tinyml_replay_radar_bench);
    return ctx.failures;
}
