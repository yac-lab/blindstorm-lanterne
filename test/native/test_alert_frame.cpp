#include <stddef.h>
#include <string.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"
#include "core/ld2420_parser.h"
#include "test_harness.h"

// Contrat de disposition mémoire (miroir de la table filaire dans alert_frame.h).
static_assert(offsetof(bs::core::AlertFrameV2, version) == 0U, "version @0");
static_assert(offsetof(bs::core::AlertFrameV2, type) == 1U, "type @1");
static_assert(offsetof(bs::core::AlertFrameV2, seq) == 2U, "seq @2");
static_assert(offsetof(bs::core::AlertFrameV2, uptime_ms) == 4U, "uptime_ms @4");
static_assert(offsetof(bs::core::AlertFrameV2, dist_cm) == 8U, "dist_cm @8");
static_assert(offsetof(bs::core::AlertFrameV2, piezo_shock) == 10U, "piezo_shock @10");
static_assert(offsetof(bs::core::AlertFrameV2, tinyml_class) == 12U, "tinyml_class @12");
static_assert(offsetof(bs::core::AlertFrameV2, tinyml_state) == 13U, "tinyml_state @13");
static_assert(offsetof(bs::core::AlertFrameV2, confidence_pct) == 14U, "confidence_pct @14");
static_assert(offsetof(bs::core::AlertFrameV2, flags) == 15U, "flags @15");
static_assert(offsetof(bs::core::AlertFrameV2, radar_state) == 16U, "radar_state @16");
static_assert(offsetof(bs::core::AlertFrameV2, ble_count) == 17U, "ble_count @17");
static_assert(offsetof(bs::core::AlertFrameV2, node_id) == 18U, "node_id @18");
static_assert(offsetof(bs::core::AlertFrameV2, reserved) == 19U, "reserved @19");
static_assert(offsetof(bs::core::AlertFrameV2, crc) == bs::core::kAlertFrameCrcOffset, "crc @22");
static_assert(bs::core::kRadarStateMax ==
                  static_cast<uint8_t>(bs::core::RadarTargetState::PresentSimple),
              "kRadarStateMax must track RadarTargetState");

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameStatus;
using bs::core::AlertFrameType;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::kAlertFrameSize;
using Buffer = std::array<uint8_t, kAlertFrameSize>;

AlertFrameV2 makeSampleFrame() noexcept {
    AlertFrameV2 f{};
    f.type = static_cast<uint8_t>(AlertFrameType::Alert);
    f.seq = 0xBEEFU;
    f.uptime_ms = 0x12345678UL;
    f.dist_cm = 345U;
    f.piezo_shock = 0x0ABCU;
    f.tinyml_class = static_cast<uint8_t>(AlertClass::VitalSign);
    f.tinyml_state = static_cast<uint8_t>(AlertState::Confirmed);
    f.confidence_pct = 87U;
    f.flags = bs::core::kAlertFlagImuStable | bs::core::kAlertFlagBleDevices;
    f.radar_state = static_cast<uint8_t>(bs::core::RadarTargetState::Static);
    f.ble_count = 3U;
    f.node_id = 7U;
    return f;
}

// Recalcule le CRC après altération volontaire d'un champ (simule un émetteur fautif).
void resealCrc(Buffer& buf) noexcept {
    const uint16_t crc = bs::core::crc16CcittFalse(buf.data(), bs::core::kAlertFrameCrcOffset);
    buf[22] = static_cast<uint8_t>(crc & 0xFFU);
    buf[23] = static_cast<uint8_t>(crc >> 8U);
}

void test_crc16_ccitt_false_reference_vectors(bs::test::SuiteContext& ctx) {
    const char* check = "123456789";
    BS_TEST_CHECK(ctx, bs::core::crc16CcittFalse(reinterpret_cast<const uint8_t*>(check),
                                                 strlen(check)) == 0x29B1U);
    BS_TEST_CHECK(ctx, bs::core::crc16CcittFalse(nullptr, 0U) == 0xFFFFU);
    const uint8_t dummy = 0x00U;
    BS_TEST_CHECK(ctx, bs::core::crc16CcittFalse(&dummy, 0U) == 0xFFFFU);
    BS_TEST_CHECK(ctx, bs::core::crc16CcittFalse(nullptr, 8U) == 0xFFFFU);
}

void test_alert_frame_wire_layout_little_endian(bs::test::SuiteContext& ctx) {
    Buffer buf{};
    buf.fill(0xAAU);
    AlertFrameV2 f = makeSampleFrame();
    f.reserved = {0x11U, 0x22U, 0x33U}; // Doivent être émis à 0
    f.crc = 0xDEADU;                    // Doit être ignoré et recalculé

    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, buf.data(), buf.size()) == AlertFrameStatus::Ok);
    const std::array<uint8_t, 22U> expected = {
        0x02U, 0x01U, 0xEFU, 0xBEU, 0x78U, 0x56U, 0x34U, 0x12U, 0x59U, 0x01U, 0xBCU,
        0x0AU, 0x02U, 0x02U, 87U,   0x03U, 0x02U, 0x03U, 0x07U, 0x00U, 0x00U, 0x00U,
    };
    for (size_t i = 0U; i < expected.size(); ++i) {
        BS_TEST_CHECK(ctx, buf[i] == expected[i]);
    }
    const uint16_t crc = bs::core::crc16CcittFalse(expected.data(), expected.size());
    BS_TEST_CHECK(ctx, buf[22] == static_cast<uint8_t>(crc & 0xFFU));
    BS_TEST_CHECK(ctx, buf[23] == static_cast<uint8_t>(crc >> 8U));
    BS_TEST_CHECK(ctx, bs::core::verifyAlertFrameCrc(buf.data(), buf.size()));
}

void test_alert_frame_round_trip_valid(bs::test::SuiteContext& ctx) {
    const AlertFrameV2 in = makeSampleFrame();
    Buffer buf{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(in, buf.data(), buf.size()) == AlertFrameStatus::Ok);

    AlertFrameV2 out{};
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(buf.data(), buf.size(), out) == AlertFrameStatus::Ok);
    BS_TEST_CHECK(ctx, out.version == bs::core::kAlertFrameVersion);
    BS_TEST_CHECK(ctx, out.type == in.type);
    BS_TEST_CHECK(ctx, out.seq == in.seq);
    BS_TEST_CHECK(ctx, out.uptime_ms == in.uptime_ms);
    BS_TEST_CHECK(ctx, out.dist_cm == in.dist_cm);
    BS_TEST_CHECK(ctx, out.piezo_shock == in.piezo_shock);
    BS_TEST_CHECK(ctx, out.tinyml_class == in.tinyml_class);
    BS_TEST_CHECK(ctx, out.tinyml_state == in.tinyml_state);
    BS_TEST_CHECK(ctx, out.confidence_pct == in.confidence_pct);
    BS_TEST_CHECK(ctx, out.flags == in.flags);
    BS_TEST_CHECK(ctx, out.radar_state == in.radar_state);
    BS_TEST_CHECK(ctx, out.ble_count == in.ble_count);
    BS_TEST_CHECK(ctx, out.node_id == in.node_id);
    BS_TEST_CHECK(ctx, out.reserved[0] == 0U && out.reserved[1] == 0U && out.reserved[2] == 0U);
    BS_TEST_CHECK(ctx, out.crc == static_cast<uint16_t>(buf[22] | (buf[23] << 8U)));

    // Bornes : valeurs extrêmes, heartbeat par défaut, buffer plus grand accepté à l'encodage.
    AlertFrameV2 edge{};
    edge.seq = 0xFFFFU;
    edge.uptime_ms = 0xFFFFFFFFUL;
    edge.piezo_shock = 0xFFFFU;
    edge.tinyml_class = bs::core::kAlertClassMax;
    edge.tinyml_state = bs::core::kAlertStateMax;
    edge.confidence_pct = bs::core::kAlertConfidenceMax;
    edge.flags = bs::core::kAlertFlagMask;
    edge.radar_state = bs::core::kRadarStateMax;
    edge.ble_count = 0xFFU;
    edge.node_id = 0xFFU;
    std::array<uint8_t, bs::hw::kLoraMaxPayloadBytes> big{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(edge, big.data(), big.size()) == AlertFrameStatus::Ok);
    AlertFrameV2 edge_out{};
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(big.data(), kAlertFrameSize, edge_out) ==
                           AlertFrameStatus::Ok);
    BS_TEST_CHECK(ctx, edge_out.type == static_cast<uint8_t>(AlertFrameType::Heartbeat));
    BS_TEST_CHECK(ctx, edge_out.seq == 0xFFFFU);
    BS_TEST_CHECK(ctx, edge_out.uptime_ms == 0xFFFFFFFFUL);
    BS_TEST_CHECK(ctx, edge_out.dist_cm == bs::core::kAlertDistUnknown);
    BS_TEST_CHECK(ctx, edge_out.piezo_shock == 0xFFFFU);
    BS_TEST_CHECK(ctx, edge_out.flags == bs::core::kAlertFlagMask);
    BS_TEST_CHECK(ctx, edge_out.ble_count == 0xFFU);
    BS_TEST_CHECK(ctx, edge_out.node_id == 0xFFU);
}

void test_alert_frame_corrupted_crc_rejected(bs::test::SuiteContext& ctx) {
    Buffer good{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(makeSampleFrame(), good.data(), good.size()) ==
                           AlertFrameStatus::Ok);

    AlertFrameV2 out{};
    out.node_id = 0x42U; // Sentinelle : `out` ne doit pas être modifié en cas d'échec

    // Inversion d'un bit dans chaque octet (charge utile et CRC) : toujours détectée.
    for (size_t i = 0U; i < kAlertFrameSize; ++i) {
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            Buffer bad = good;
            bad[i] = static_cast<uint8_t>(bad[i] ^ static_cast<uint8_t>(1U << bit));
            BS_TEST_CHECK(ctx, !bs::core::verifyAlertFrameCrc(bad.data(), bad.size()));
            BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(bad.data(), bad.size(), out) ==
                                   AlertFrameStatus::BadCrc);
        }
    }

    // Rafale : CRC remis à zéro, octets réservés non nuls sans re-scellement.
    Buffer zero_crc = good;
    zero_crc[22] = 0U;
    zero_crc[23] = 0U;
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(zero_crc.data(), zero_crc.size(), out) ==
                           AlertFrameStatus::BadCrc);
    Buffer reserved_noise = good;
    reserved_noise[20] = 0x5AU;
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(reserved_noise.data(), reserved_noise.size(), out) ==
                           AlertFrameStatus::BadCrc);
    BS_TEST_CHECK(ctx, out.node_id == 0x42U);
}

void test_alert_frame_invalid_version_and_size(bs::test::SuiteContext& ctx) {
    Buffer good{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(makeSampleFrame(), good.data(), good.size()) ==
                           AlertFrameStatus::Ok);
    AlertFrameV2 out{};
    out.node_id = 0x42U;

    // Taille : trop courte, trop longue, vide, buffer nul.
    std::array<uint8_t, kAlertFrameSize + 1U> longer{};
    memcpy(longer.data(), good.data(), good.size());
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(good.data(), kAlertFrameSize - 1U, out) ==
                           AlertFrameStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(longer.data(), longer.size(), out) ==
                           AlertFrameStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(good.data(), 0U, out) == AlertFrameStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(nullptr, kAlertFrameSize, out) ==
                           AlertFrameStatus::NullBuffer);
    BS_TEST_CHECK(ctx, !bs::core::verifyAlertFrameCrc(good.data(), kAlertFrameSize - 1U));
    BS_TEST_CHECK(ctx, !bs::core::verifyAlertFrameCrc(nullptr, kAlertFrameSize));

    // Version : CRC valide mais version 0, 1 (V1 historique), 3 et 0xFF.
    const std::array<uint8_t, 4U> bad_versions = {0x00U, 0x01U, 0x03U, 0xFFU};
    for (size_t i = 0U; i < bad_versions.size(); ++i) {
        Buffer bad = good;
        bad[0] = bad_versions[i];
        resealCrc(bad);
        BS_TEST_CHECK(ctx, bs::core::verifyAlertFrameCrc(bad.data(), bad.size()));
        BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(bad.data(), bad.size(), out) ==
                               AlertFrameStatus::BadVersion);
    }
    BS_TEST_CHECK(ctx, out.node_id == 0x42U);

    // L'encodeur refuse aussi une version erronée ou un buffer trop petit.
    AlertFrameV2 f = makeSampleFrame();
    Buffer sink{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, sink.data(), kAlertFrameSize - 1U) ==
                           AlertFrameStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, nullptr, kAlertFrameSize) ==
                           AlertFrameStatus::NullBuffer);
    f.version = 1U;
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, sink.data(), sink.size()) ==
                           AlertFrameStatus::BadVersion);
}

void test_alert_frame_invalid_type_and_fields(bs::test::SuiteContext& ctx) {
    Buffer good{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(makeSampleFrame(), good.data(), good.size()) ==
                           AlertFrameStatus::Ok);
    AlertFrameV2 out{};

    struct Mutation {
        size_t offset;
        uint8_t value;
        AlertFrameStatus expected;
    };
    const std::array<Mutation, 9U> mutations = {{
        {1U, 0x00U, AlertFrameStatus::BadType},
        {1U, 0x03U, AlertFrameStatus::BadType},
        {12U, static_cast<uint8_t>(bs::core::kAlertClassMax + 1U), AlertFrameStatus::BadField},
        {13U, static_cast<uint8_t>(bs::core::kAlertStateMax + 1U), AlertFrameStatus::BadField},
        {14U, 101U, AlertFrameStatus::BadField},
        {14U, 0xFFU, AlertFrameStatus::BadField},
        {15U, 0x10U, AlertFrameStatus::BadField},
        {15U, 0x80U, AlertFrameStatus::BadField},
        {16U, static_cast<uint8_t>(bs::core::kRadarStateMax + 1U), AlertFrameStatus::BadField},
    }};
    for (size_t i = 0U; i < mutations.size(); ++i) {
        Buffer bad = good;
        bad[mutations[i].offset] = mutations[i].value;
        resealCrc(bad);
        BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(bad.data(), bad.size(), out) == mutations[i].expected);
    }

    // Octets réservés non nuls mais correctement scellés : tolérés (compatibilité ascendante).
    Buffer reserved = good;
    reserved[19] = 0x01U;
    reserved[21] = 0xFFU;
    resealCrc(reserved);
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(reserved.data(), reserved.size(), out) ==
                           AlertFrameStatus::Ok);
    BS_TEST_CHECK(ctx, out.reserved[0] == 0x01U && out.reserved[2] == 0xFFU);

    // Encodeur : mêmes règles de validation.
    AlertFrameV2 f = makeSampleFrame();
    Buffer sink{};
    f.confidence_pct = 101U;
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, sink.data(), sink.size()) == AlertFrameStatus::BadField);
    f = makeSampleFrame();
    f.type = 0U;
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, sink.data(), sink.size()) == AlertFrameStatus::BadType);
}

} // namespace

int run_alert_frame_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "crc16_ccitt_false_reference_vectors",
                          test_crc16_ccitt_false_reference_vectors);
    bs::test::runTestCase(ctx, "alert_frame_wire_layout_little_endian",
                          test_alert_frame_wire_layout_little_endian);
    bs::test::runTestCase(ctx, "alert_frame_round_trip_valid", test_alert_frame_round_trip_valid);
    bs::test::runTestCase(ctx, "alert_frame_corrupted_crc_rejected",
                          test_alert_frame_corrupted_crc_rejected);
    bs::test::runTestCase(ctx, "alert_frame_invalid_version_and_size",
                          test_alert_frame_invalid_version_and_size);
    bs::test::runTestCase(ctx, "alert_frame_invalid_type_and_fields",
                          test_alert_frame_invalid_type_and_fields);
    return ctx.failures;
}
