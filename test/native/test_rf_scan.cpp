#include <stddef.h>
#include <string.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"
#include "core/rf_scan_core.h"
#include "core/rf_scan_frame.h"
#include "core/tactical_msg.h"
#include "test_harness.h"

namespace {

using bs::core::BleScanTally;
using bs::core::RfDeviceTable;
using bs::core::RfScanCmdFrame;
using bs::core::RfScanCommandParser;
using bs::core::RfScanCore;
using bs::core::RfScanFrame;
using bs::core::RfScanFrameStatus;
using bs::core::RfScanMode;
using bs::core::RfScanOutcome;
using bs::core::RfScanPhase;
using bs::core::RfScanRequestResult;
using bs::core::RfScanSession;
using bs::core::WifiFrameKind;
using Header = std::array<uint8_t, 24U>;

// Vecteurs de référence partagés avec station/test_station.py (RF_GOLDEN, RF_CMD_GOLDEN,
// RF_RELAY_GOLDEN) et app/test/support/frames.dart (rfScanGolden, rfCmdGolden).
// Sonde 1, scan_seq 42, flags 0x0F (complet, BLE OK, Wi-Fi OK, QG), 20 s, BLE 7/2 à
// -58 dBm, Wi-Fi 5/1 à -62 dBm, 3 AP, 11 canaux, CRC 0xAAE9.
constexpr uint8_t kRfGolden[16] = {0xFE, 0x4F, 0x01, 0x2A, 0x0F, 0x14, 0x07, 0x02,
                                   0xC6, 0x05, 0x01, 0xC2, 0x03, 0x0B, 0xE9, 0xAA};
// Toutes les Sondes, cmd_seq 42, mode complet, CRC 0x6DC5.
constexpr uint8_t kCmdGolden[7] = {0xFE, 0x50, 0x00, 0x2A, 0x01, 0xC5, 0x6D};
// Enveloppe Passerelle : RSSI -97 dBm, SNR -7,5 dB (-30 quarts), puis kRfGolden.
constexpr uint8_t kRelayHeader[5] = {0xFE, 0x53, 0x9F, 0xFF, 0xE2};

RfScanFrame goldenFrame() noexcept {
    RfScanFrame f{};
    f.node_id = 1U;
    f.scan_seq = 42U;
    f.flags = 0x0FU;
    f.duration_s = 20U;
    f.ble_count = 7U;
    f.ble_close_count = 2U;
    f.ble_max_rssi = -58;
    f.wifi_clients = 5U;
    f.wifi_close_clients = 1U;
    f.wifi_max_rssi = -62;
    f.wifi_aps = 3U;
    f.channels_scanned = 11U;
    return f;
}

void reseal(uint8_t* buf, size_t len) noexcept {
    const uint16_t crc = bs::core::crc16CcittFalse(buf, len - 2U);
    buf[len - 2U] = static_cast<uint8_t>(crc & 0xFFU);
    buf[len - 1U] = static_cast<uint8_t>(crc >> 8U);
}

// En-tête 802.11 minimal (24 octets) : type/sous-type, ToDS/FromDS et 3 adresses
// dont le dernier octet vaut `a1`, `a2`, `a3` (préfixe 02:00:00:00:00 unicast).
Header header(uint8_t type, uint8_t subtype, uint8_t ds, uint8_t a1, uint8_t a2,
              uint8_t a3) noexcept {
    Header h{};
    h[0] = static_cast<uint8_t>((type << 2U) | (subtype << 4U));
    h[1] = ds;
    const uint8_t prefix[5] = {0x02U, 0x00U, 0x00U, 0x00U, 0x00U};
    memcpy(&h[4], prefix, 5U);
    h[9] = a1;
    memcpy(&h[10], prefix, 5U);
    h[15] = a2;
    memcpy(&h[16], prefix, 5U);
    h[21] = a3;
    return h;
}

Header probeReq(uint8_t client) noexcept { return header(0U, 0x04U, 0U, 0xFFU, client, 0xFFU); }
Header beacon(uint8_t ap, uint8_t bssid) noexcept { return header(0U, 0x08U, 0U, 0xFFU, ap, bssid); }
Header probeResp(uint8_t ap) noexcept { return header(0U, 0x05U, 0U, 0x99U, ap, ap); }
// Data : ToDS=1 (station -> AP) ; addr1 = AP, addr2 = client.
Header dataUp(uint8_t ap, uint8_t client) noexcept { return header(2U, 0x00U, 0x01U, ap, client, ap); }
// Data : FromDS=1 (AP -> station) ; addr2 = AP.
Header dataDown(uint8_t client, uint8_t ap) noexcept { return header(2U, 0x00U, 0x02U, client, ap, ap); }

// ----------------------------------------------------------------------------
// Trames FE 4F / FE 50 / FE 53
// ----------------------------------------------------------------------------

void test_rf_frame_golden_round_trip(bs::test::SuiteContext& ctx) {
    uint8_t out[bs::core::kRfScanFrameSize] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(goldenFrame(), out, sizeof(out)) ==
                           RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, memcmp(out, kRfGolden, sizeof(kRfGolden)) == 0);
    RfScanFrame d{};
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(kRfGolden, sizeof(kRfGolden), d) ==
                           RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, d.node_id == 1U && d.scan_seq == 42U && d.flags == 0x0FU);
    BS_TEST_CHECK(ctx, d.duration_s == 20U && d.ble_count == 7U && d.ble_close_count == 2U);
    BS_TEST_CHECK(ctx, d.ble_max_rssi == -58 && d.wifi_max_rssi == -62);
    BS_TEST_CHECK(ctx, d.wifi_clients == 5U && d.wifi_close_clients == 1U && d.wifi_aps == 3U);
    BS_TEST_CHECK(ctx, d.channels_scanned == 11U && d.crc == 0xAAE9U);
}

void test_rf_frame_negative_rssi_extremes(bs::test::SuiteContext& ctx) {
    RfScanFrame f{};
    f.ble_max_rssi = -127;
    f.wifi_max_rssi = -1;
    uint8_t out[16] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(f, out, sizeof(out)) == RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, out[8] == 0x81U && out[11] == 0xFFU);
    RfScanFrame d{};
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(out, sizeof(out), d) == RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, d.ble_max_rssi == -127 && d.wifi_max_rssi == -1);
}

void test_rf_frame_rejects_corruption_and_bad_fields(bs::test::SuiteContext& ctx) {
    uint8_t buf[16];
    RfScanFrame sentinel{};
    sentinel.scan_seq = 99U;
    memcpy(buf, kRfGolden, sizeof(buf));
    buf[6] ^= 0x01U; // CRC corrompu
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(buf, sizeof(buf), sentinel) ==
                           RfScanFrameStatus::BadCrc);
    BS_TEST_CHECK(ctx, sentinel.scan_seq == 99U); // jamais modifié en cas d'échec
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(kRfGolden, 15U, sentinel) ==
                           RfScanFrameStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(nullptr, 16U, sentinel) ==
                           RfScanFrameStatus::NullBuffer);
    memcpy(buf, kRfGolden, sizeof(buf));
    buf[1] = 0x4DU; // magic FE 4D
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(buf, sizeof(buf), sentinel) ==
                           RfScanFrameStatus::BadMagic);
    // Champs incohérents, CRC pourtant valide.
    const size_t offsets[] = {4U, 7U, 10U, 13U};
    const uint8_t values[] = {0x20U, 8U, 6U, 15U}; // flag réservé, proches > total, canal 15
    for (size_t i = 0U; i < 4U; ++i) {
        memcpy(buf, kRfGolden, sizeof(buf));
        buf[offsets[i]] = values[i];
        reseal(buf, sizeof(buf));
        BS_TEST_CHECK(ctx, bs::core::decodeRfScanFrame(buf, sizeof(buf), sentinel) ==
                               RfScanFrameStatus::BadField);
    }
    RfScanFrame bad = goldenFrame();
    bad.ble_close_count = 8U;
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(bad, buf, sizeof(buf)) ==
                           RfScanFrameStatus::BadField);
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(goldenFrame(), buf, 15U) ==
                           RfScanFrameStatus::BadLength);
}

void test_rf_cmd_golden_round_trip(bs::test::SuiteContext& ctx) {
    RfScanCmdFrame cmd{};
    cmd.target_node_id = 0U;
    cmd.cmd_seq = 42U;
    cmd.mode = static_cast<uint8_t>(RfScanMode::Full);
    uint8_t out[7] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanCmd(cmd, out, sizeof(out)) == RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, memcmp(out, kCmdGolden, sizeof(kCmdGolden)) == 0);
    RfScanCmdFrame d{};
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanCmd(kCmdGolden, 7U, d) == RfScanFrameStatus::Ok);
    BS_TEST_CHECK(ctx, d.target_node_id == 0U && d.cmd_seq == 42U && d.mode == 1U);
    uint8_t buf[7];
    memcpy(buf, kCmdGolden, sizeof(buf));
    buf[3] ^= 0x10U;
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanCmd(buf, 7U, d) == RfScanFrameStatus::BadCrc);
    memcpy(buf, kCmdGolden, sizeof(buf));
    buf[4] = 2U; // mode inconnu
    reseal(buf, sizeof(buf));
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanCmd(buf, 7U, d) == RfScanFrameStatus::BadField);
    cmd.mode = 2U;
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanCmd(cmd, out, sizeof(out)) == RfScanFrameStatus::BadField);
    BS_TEST_CHECK(ctx, bs::core::decodeRfScanCmd(kCmdGolden, 6U, d) == RfScanFrameStatus::BadLength);
}

void test_rf_relay_envelope(bs::test::SuiteContext& ctx) {
    uint8_t out[bs::core::kRfScanRelaySize] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanRelay(kRfGolden, 16U, -97, -30, out, sizeof(out)) ==
                           21U);
    BS_TEST_CHECK(ctx, memcmp(out, kRelayHeader, 5U) == 0);
    BS_TEST_CHECK(ctx, memcmp(&out[5], kRfGolden, 16U) == 0);
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanRelay(kCmdGolden, 7U, 0, 0, out, sizeof(out)) == 0U);
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanRelay(kRfGolden, 16U, 0, 0, out, 20U) == 0U);
}

void test_rf_frames_never_confused_with_other_contracts(bs::test::SuiteContext& ctx) {
    // FE 4F / FE 50 : ni Trame d'alerte, ni message tactique dans un sens ou l'autre.
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(kRfGolden, 16U) ==
                           bs::core::LoraPayloadKind::Invalid);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(kCmdGolden, 7U) ==
                           bs::core::LoraPayloadKind::Invalid);
    BS_TEST_CHECK(ctx, !bs::core::verifyAlertFrameCrc(kRfGolden, 16U));
    bs::core::TacticalMsgFrame msg{};
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(kRfGolden, 16U, msg) !=
                           bs::core::TacticalMsgStatus::Ok);
    // Message FE 4D de 16 octets (texte de 9 octets) : jamais pris pour un bilan.
    bs::core::TacticalMsgFrame up{};
    up.node_id = 1U;
    up.msg_seq = 42U;
    up.text_len = 9U;
    memcpy(up.text.data(), "Zone sure", 9U);
    uint8_t wire[bs::core::kTacticalMsgMaxSize] = {};
    size_t len = 0U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(up, wire, sizeof(wire), len) ==
                           bs::core::TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, len == 16U);
    BS_TEST_CHECK(ctx, !bs::core::isRfScanFrame(wire, len));
    up.magic[1] = bs::core::kTacticalDownMagic1;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(up, wire, sizeof(wire), len) ==
                           bs::core::TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, !bs::core::isRfScanFrame(wire, len) && !bs::core::isRfScanCmd(wire, 7U));
    // Trame d'alerte valide : jamais un bilan (taille et magic différents).
    bs::core::AlertFrameV2 alert{};
    uint8_t enc[24] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(alert, enc, sizeof(enc)) ==
                           bs::core::AlertFrameStatus::Ok);
    BS_TEST_CHECK(ctx, !bs::core::isRfScanFrame(enc, 16U) && !bs::core::isRfScanFrame(enc, 24U));
}

void test_rf_command_parser(bs::test::SuiteContext& ctx) {
    RfScanCommandParser p;
    auto feedLine = [&p](const char* line, uint32_t now) {
        bool ready = false;
        for (const char* c = line; *c != '\0'; ++c) {
            ready = p.feed(static_cast<uint8_t>(*c), now);
        }
        return ready;
    };
    BS_TEST_CHECK(ctx, feedLine("SCAN_RF\n", 0U) && p.mode() == RfScanMode::Fast);
    BS_TEST_CHECK(ctx, feedLine("SCAN_RF:FULL\r\n", 10U) && p.mode() == RfScanMode::Full);
    BS_TEST_CHECK(ctx, feedLine("SCAN_RF:FAST  \n", 20U) && p.mode() == RfScanMode::Fast);
    BS_TEST_CHECK(ctx, !feedLine("MSG:SCAN_RF\n", 30U));
    BS_TEST_CHECK(ctx, !feedLine("SCAN_RF:SLOW\n", 40U));
    BS_TEST_CHECK(ctx, !feedLine("SCAN_RF:FULLXXXXXXXXXXXXXXXXXX\n", 50U));
    BS_TEST_CHECK(ctx, !feedLine("scan_rf\n", 60U));
    BS_TEST_CHECK(ctx, p.rejectedLines() == 1U);
    // Ligne interrompue : abandonnée après le délai d'inactivité.
    BS_TEST_CHECK(ctx, !feedLine("SCAN_", 100U));
    BS_TEST_CHECK(ctx, !feedLine("RF\n", 100U + bs::hw::kTacticalLineIdleMs + 1U));
    BS_TEST_CHECK(ctx, feedLine("SCAN_RF:FULL\n", 5000U) && p.mode() == RfScanMode::Full);
}

// ----------------------------------------------------------------------------
// Analyse 802.11
// ----------------------------------------------------------------------------

void test_wifi_probe_request_and_ap_frames(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h = probeReq(0x11U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -70) == WifiFrameKind::ProbeRequest);
    h = beacon(0xA1U, 0xA1U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -50) == WifiFrameKind::Beacon);
    h = beacon(0xA2U, 0xB2U); // addr3 (BSSID) différente : 2 points d'accès
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -60) == WifiFrameKind::Beacon);
    h = probeResp(0xA3U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -80) == WifiFrameKind::ProbeResponse);
    const bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == 1U && s.close_clients == 0U && s.max_rssi == -70);
    BS_TEST_CHECK(ctx, s.aps == 4U);
}

void test_wifi_data_to_ds_counts_client_and_ap(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h = dataUp(0xA1U, 0x21U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -60) == WifiFrameKind::DataToAp);
    h = dataUp(0xA1U, 0x22U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -84) == WifiFrameKind::DataToAp);
    const bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == 2U && s.close_clients == 1U && s.max_rssi == -60);
    BS_TEST_CHECK(ctx, s.aps == 1U); // addr1 enregistrée comme AP connu
}

void test_wifi_rejects_downlink_weak_short_and_group(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h = dataDown(0x21U, 0xA1U); // FromDS=1 : descendant AP -> station
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    h = header(2U, 0x00U, 0x03U, 0xA1U, 0x21U, 0xA2U); // WDS ToDS=FromDS=1
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    h = header(2U, 0x00U, 0x00U, 0xA1U, 0x21U, 0xA2U); // IBSS
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    h = probeReq(0x11U);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -86) == WifiFrameKind::Ignored);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -85) == WifiFrameKind::ProbeRequest);
    BS_TEST_CHECK(ctx, core.ingest(h.data(), 23U, -40) == WifiFrameKind::Ignored);
    BS_TEST_CHECK(ctx, core.ingest(nullptr, 24U, -40) == WifiFrameKind::Ignored);
    h = probeReq(0x12U);
    h[10] = 0x03U; // adresse de groupe (bit I/G)
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    h = header(1U, 0x0DU, 0U, 0x11U, 0x12U, 0x13U); // contrôle (ACK)
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    h = probeReq(0x13U);
    h[0] |= 0x01U; // version de protocole != 0
    BS_TEST_CHECK(ctx, core.ingest(h.data(), h.size(), -40) == WifiFrameKind::Ignored);
    const bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == 1U && s.aps == 0U && s.close_clients == 0U);
}

void test_wifi_client_promoted_to_close_on_stronger_packet(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h = probeReq(0x11U);
    (void)core.ingest(h.data(), h.size(), -78);
    BS_TEST_CHECK(ctx, core.summarize().close_clients == 0U);
    h = dataUp(0xA1U, 0x11U); // même client, plus fort
    (void)core.ingest(h.data(), h.size(), -62);
    h = probeReq(0x11U);
    (void)core.ingest(h.data(), h.size(), -80); // plus faible : meilleur RSSI conservé
    const bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == 1U && s.close_clients == 1U && s.max_rssi == -62);
    BS_TEST_CHECK(ctx, core.clientEntries() == 1U);
}

void test_wifi_ap_seen_in_beacon_excluded_from_clients(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h = beacon(0x31U, 0x31U);
    (void)core.ingest(h.data(), h.size(), -55);
    h = dataUp(0xA1U, 0x31U); // même MAC émettant en Data ToDS (répéteur)
    (void)core.ingest(h.data(), h.size(), -50);
    h = probeReq(0x41U);
    (void)core.ingest(h.data(), h.size(), -66);
    bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == 1U && s.close_clients == 1U && s.max_rssi == -66);
    BS_TEST_CHECK(ctx, s.aps == 2U); // 0x31 + addr1 0xA1
    // Ordre inverse : client vu d'abord, AP ensuite -> toujours exclu.
    RfScanCore other;
    h = probeReq(0x51U);
    (void)other.ingest(h.data(), h.size(), -60);
    h = probeResp(0x51U);
    (void)other.ingest(h.data(), h.size(), -60);
    s = other.summarize();
    BS_TEST_CHECK(ctx, s.clients == 0U && s.max_rssi == bs::core::kRfRssiNone && s.aps == 1U);
}

void test_wifi_tables_saturate_and_clear_zeroes_memory(bs::test::SuiteContext& ctx) {
    RfScanCore core;
    Header h{};
    for (uint32_t i = 0U; i < 200U; ++i) {
        h = probeReq(static_cast<uint8_t>(i));
        h[14] = static_cast<uint8_t>(i >> 8U); // octets distincts : 200 clients
        h[13] = 0x10U;
        (void)core.ingest(h.data(), h.size(), -70);
        h = beacon(static_cast<uint8_t>(i), static_cast<uint8_t>(i));
        h[13] = 0x20U;
        h[19] = 0x20U;
        (void)core.ingest(h.data(), h.size(), -70);
    }
    BS_TEST_CHECK(ctx, core.clientEntries() == RfScanCore::kClientSlots);
    BS_TEST_CHECK(ctx, core.apEntries() == RfScanCore::kApSlots);
    BS_TEST_CHECK(ctx, core.dropped() > 0U);
    const bs::core::WifiScanSummary s = core.summarize();
    BS_TEST_CHECK(ctx, s.clients == RfScanCore::kClientSlots && s.aps == RfScanCore::kApSlots);
    // Un client déjà connu reste mis à jour quand la table est pleine.
    h = probeReq(0U);
    h[13] = 0x10U;
    h[14] = 0U;
    (void)core.ingest(h.data(), h.size(), -40);
    BS_TEST_CHECK(ctx, core.summarize().max_rssi == -40);
    core.clear();
    BS_TEST_CHECK(ctx, core.isZeroed());
    BS_TEST_CHECK(ctx, core.summarize().clients == 0U && core.summarize().aps == 0U);
}

void test_device_table_and_fnv(bs::test::SuiteContext& ctx) {
    // Vecteurs FNV-1a 32 bits de référence.
    BS_TEST_CHECK(ctx, bs::core::fnv1a32(nullptr, 0U) == 2166136261U);
    const uint8_t a[] = {'a'};
    BS_TEST_CHECK(ctx, bs::core::fnv1a32(a, 1U) == 0xE40C292CU);
    const uint8_t foobar[] = {'f', 'o', 'o', 'b', 'a', 'r'};
    BS_TEST_CHECK(ctx, bs::core::fnv1a32(foobar, 6U) == 0xBF9CF968U);
    RfDeviceTable<2> t;
    BS_TEST_CHECK(ctx, t.observe(1U, -80) && t.observe(2U, -70) && !t.observe(3U, -60));
    BS_TEST_CHECK(ctx, t.observe(1U, -65) && t.dropped() == 1U);
    const bs::core::RfDeviceStats st = bs::core::summarizeDevices<2, 2>(t, nullptr);
    BS_TEST_CHECK(ctx, st.count == 2U && st.close_count == 1U && st.max_rssi == -65);
    t.clear();
    BS_TEST_CHECK(ctx, t.isZeroed());
}

void test_ble_tally_counts_close_devices(bs::test::SuiteContext& ctx) {
    BleScanTally tally;
    const uint8_t phone[6] = {0x4C, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t watch[6] = {0x4C, 0x11, 0x22, 0x33, 0x44, 0x56};
    const uint8_t far[6] = {0x4C, 0x11, 0x22, 0x33, 0x44, 0x57};
    BS_TEST_CHECK(ctx, tally.observe(phone, -75));
    BS_TEST_CHECK(ctx, tally.observe(phone, -60)); // promu « proche »
    BS_TEST_CHECK(ctx, tally.observe(watch, -84));
    BS_TEST_CHECK(ctx, !tally.observe(far, -90));
    BS_TEST_CHECK(ctx, !tally.observe(nullptr, -40));
    bs::core::RfDeviceStats st = tally.stats();
    BS_TEST_CHECK(ctx, st.count == 2U && st.close_count == 1U && st.max_rssi == -60);
    tally.clear();
    BS_TEST_CHECK(ctx, tally.isZeroed());
    st = tally.stats();
    BS_TEST_CHECK(ctx, st.count == 0U && st.max_rssi == bs::core::kRfRssiNone);
}

void test_channel_plans(bs::test::SuiteContext& ctx) {
    BS_TEST_CHECK(ctx, bs::core::rfScanPlanLength(RfScanMode::Fast) == 3U);
    BS_TEST_CHECK(ctx, bs::core::rfScanPlanLength(RfScanMode::Full) == 11U);
    BS_TEST_CHECK(ctx, bs::core::rfScanWifiPlanMs(RfScanMode::Fast) == 7800U);
    BS_TEST_CHECK(ctx, bs::core::rfScanWifiPlanMs(RfScanMode::Full) == 15400U);
    BS_TEST_CHECK(ctx, bs::core::rfScanPlanSlot(RfScanMode::Full, 0U).channel == 1U);
    BS_TEST_CHECK(ctx, bs::core::rfScanPlanSlot(RfScanMode::Full, 2U).channel == 11U);
    BS_TEST_CHECK(ctx, bs::core::rfScanPlanSlot(RfScanMode::Full, 99U).channel == 10U);
    // Les 11 canaux 1..11 sont tous couverts exactement une fois.
    uint32_t seen = 0U;
    for (size_t i = 0U; i < 11U; ++i) {
        seen |= 1U << bs::core::rfScanPlanSlot(RfScanMode::Full, i).channel;
    }
    BS_TEST_CHECK(ctx, seen == 0x0FFEU);
    BS_TEST_CHECK(ctx, bs::core::rfScanBleWindowMs(RfScanMode::Fast) == 3500U);
    BS_TEST_CHECK(ctx, bs::core::rfScanBleWindowMs(RfScanMode::Full) == 4000U);
}

// ----------------------------------------------------------------------------
// Séquenceur
// ----------------------------------------------------------------------------

void test_session_gating_and_cooldown(bs::test::SuiteContext& ctx) {
    RfScanSession s(1U, 0xFFU);
    BS_TEST_CHECK(ctx, s.request(RfScanMode::Fast, false, 1000U) == RfScanRequestResult::Accepted);
    BS_TEST_CHECK(ctx, s.phase() == RfScanPhase::WaitRadioIdle);
    BS_TEST_CHECK(ctx, s.request(RfScanMode::Full, true, 1100U) == RfScanRequestResult::Busy);
    BS_TEST_CHECK(ctx, !s.radioReady(true, 1500U)); // TX en cours
    BS_TEST_CHECK(ctx, s.radioReady(true, 2000U));  // borne 1 s atteinte
    BS_TEST_CHECK(ctx, s.phase() == RfScanPhase::Ble);
    s.enterWifi();
    s.enterFinish();
    RfScanOutcome o{};
    o.ble_ok = true;
    o.wifi_ok = true;
    o.channels_scanned = 3U;
    const RfScanFrame f = s.complete(o, 13000U);
    BS_TEST_CHECK(ctx, f.scan_seq == 0xFFU && s.nextSeq() == 0U); // wrap 0xFF -> 0
    BS_TEST_CHECK(ctx, f.duration_s == 12U && f.node_id == 1U);
    BS_TEST_CHECK(ctx, !s.active());
    BS_TEST_CHECK(ctx, s.request(RfScanMode::Fast, false, 22999U) ==
                           RfScanRequestResult::CoolingDown);
    BS_TEST_CHECK(ctx, s.request(RfScanMode::Fast, false, 23000U) == RfScanRequestResult::Accepted);
    BS_TEST_CHECK(ctx, s.radioReady(false, 23000U)); // radio libre : aussitôt
}

void test_session_builds_flags(bs::test::SuiteContext& ctx) {
    RfScanSession s(1U, 7U);
    // Complet déclenché par le QG, tout réussi.
    (void)s.request(RfScanMode::Full, true, 0U);
    RfScanOutcome o{};
    o.ble_ok = true;
    o.ble.count = 4U;
    o.ble.close_count = 1U;
    o.ble.max_rssi = -61;
    o.wifi_ok = true;
    o.wifi.clients = 2U;
    o.wifi.close_clients = 2U;
    o.wifi.max_rssi = -50;
    o.wifi.aps = 6U;
    o.channels_scanned = 11U;
    RfScanFrame f = s.complete(o, 19600U);
    BS_TEST_CHECK(ctx, f.flags == 0x0FU && f.duration_s == 20U);
    BS_TEST_CHECK(ctx, f.ble_count == 4U && f.ble_max_rssi == -61 && f.wifi_aps == 6U);
    // Wi-Fi en échec : BLE publié seul, champs Wi-Fi neutres, pas « partiel ».
    (void)s.request(RfScanMode::Fast, false, 40000U);
    o.wifi_ok = false;
    o.channels_scanned = 0U;
    f = s.complete(o, 44000U);
    BS_TEST_CHECK(ctx, f.flags == bs::core::kRfScanFlagBleOk);
    BS_TEST_CHECK(ctx, f.wifi_clients == 0U && f.wifi_aps == 0U &&
                           f.wifi_max_rssi == bs::core::kRfRssiNone);
    // Plan incomplet -> partiel ; aucun appareil BLE -> RSSI -127.
    (void)s.request(RfScanMode::Full, false, 60000U);
    o.wifi_ok = true;
    o.channels_scanned = 5U;
    o.ble.count = 0U;
    o.ble.close_count = 0U;
    o.ble.max_rssi = -30;
    f = s.complete(o, 75000U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kRfScanFlagPartial) != 0U);
    BS_TEST_CHECK(ctx, (f.flags & bs::core::kRfScanFlagFull) != 0U);
    BS_TEST_CHECK(ctx, f.ble_max_rssi == bs::core::kRfRssiNone && f.channels_scanned == 5U);
    uint8_t out[16] = {};
    BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(f, out, sizeof(out)) == RfScanFrameStatus::Ok);
    // Garde-fou de durée totale.
    (void)s.request(RfScanMode::Full, false, 100000U);
    BS_TEST_CHECK(ctx, !s.overdue(100000U + bs::hw::kRfScanMaxDurationMs - 1U));
    BS_TEST_CHECK(ctx, s.overdue(100000U + bs::hw::kRfScanMaxDurationMs));
}

} // namespace

int run_rf_scan_tests() noexcept {
    bs::test::SuiteContext ctx;
    bs::test::runTestCase(ctx, "rf_frame_golden_round_trip", test_rf_frame_golden_round_trip);
    bs::test::runTestCase(ctx, "rf_frame_negative_rssi_extremes",
                          test_rf_frame_negative_rssi_extremes);
    bs::test::runTestCase(ctx, "rf_frame_rejects_corruption_and_bad_fields",
                          test_rf_frame_rejects_corruption_and_bad_fields);
    bs::test::runTestCase(ctx, "rf_cmd_golden_round_trip", test_rf_cmd_golden_round_trip);
    bs::test::runTestCase(ctx, "rf_relay_envelope", test_rf_relay_envelope);
    bs::test::runTestCase(ctx, "rf_frames_never_confused_with_other_contracts",
                          test_rf_frames_never_confused_with_other_contracts);
    bs::test::runTestCase(ctx, "rf_command_parser", test_rf_command_parser);
    bs::test::runTestCase(ctx, "wifi_probe_request_and_ap_frames",
                          test_wifi_probe_request_and_ap_frames);
    bs::test::runTestCase(ctx, "wifi_data_to_ds_counts_client_and_ap",
                          test_wifi_data_to_ds_counts_client_and_ap);
    bs::test::runTestCase(ctx, "wifi_rejects_downlink_weak_short_and_group",
                          test_wifi_rejects_downlink_weak_short_and_group);
    bs::test::runTestCase(ctx, "wifi_client_promoted_to_close_on_stronger_packet",
                          test_wifi_client_promoted_to_close_on_stronger_packet);
    bs::test::runTestCase(ctx, "wifi_ap_seen_in_beacon_excluded_from_clients",
                          test_wifi_ap_seen_in_beacon_excluded_from_clients);
    bs::test::runTestCase(ctx, "wifi_tables_saturate_and_clear_zeroes_memory",
                          test_wifi_tables_saturate_and_clear_zeroes_memory);
    bs::test::runTestCase(ctx, "device_table_and_fnv", test_device_table_and_fnv);
    bs::test::runTestCase(ctx, "ble_tally_counts_close_devices", test_ble_tally_counts_close_devices);
    bs::test::runTestCase(ctx, "channel_plans", test_channel_plans);
    bs::test::runTestCase(ctx, "session_gating_and_cooldown", test_session_gating_and_cooldown);
    bs::test::runTestCase(ctx, "session_builds_flags", test_session_builds_flags);
    return ctx.failures;
}
