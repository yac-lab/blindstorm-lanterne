// Contrat commun du firmware, de la Station et de l'app : contract/protocol.json.
// Nous y comparons les codecs et les analyseurs de src/core/, octet par octet.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"
#include "core/probe_engine.h"
#include "core/rf_scan_frame.h"
#include "core/tactical_msg.h"
#include "json_reader.h"
#include "test_harness.h"

namespace {

using bs::core::AlertClass;
using bs::core::AlertFrameStatus;
using bs::core::AlertFrameType;
using bs::core::AlertFrameV2;
using bs::core::AlertState;
using bs::core::RfScanCmdFrame;
using bs::core::RfScanFrame;
using bs::core::RfScanFrameStatus;
using bs::core::RfScanMode;
using bs::core::TacticalDirection;
using bs::core::TacticalMsgFrame;
using bs::core::TacticalMsgStatus;
using bs::test::Json;

// Chemins relatifs à la racine du dépôt, d'où verify.ps1 et PlatformIO lancent les tests.
constexpr char kContractPath[] = "contract/protocol.json";
constexpr char kMainPath[] = "src/main.cpp";
std::array<char, 64U * 1024U> g_contract{};
std::array<char, 64U * 1024U> g_main{};

bool readFile(const char* path, std::array<char, 64U * 1024U>& out) noexcept {
    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    const size_t len = fread(out.data(), 1U, out.size() - 1U, file);
    fclose(file);
    out[len] = '\0';
    return len > 0U && len < out.size() - 1U; // plein : fichier tronqué
}

Json section(const char* name) noexcept { return Json(g_contract.data())[name]; }

// Cas en cours, affiché par un éventuel échec : « alert_frames.knock ».
const char* caseName(const char* name, size_t index) noexcept {
    static char label[80];
    char key[40] = {};
    (void)section(name).copyKey(index, key, sizeof(key));
    snprintf(label, sizeof(label), "%s.%s", name, key);
    return label;
}

struct Bytes {
    std::array<uint8_t, 64U> data{};
    size_t len = 0U;

    bool operator==(const Bytes& other) const noexcept {
        return len > 0U && len == other.len && memcmp(data.data(), other.data.data(), len) == 0;
    }
};

Bytes hexOf(const Json& hex) noexcept {
    Bytes out{};
    char text[2U * 64U + 1U] = {};
    const size_t len = hex.copyText(text, sizeof(text));
    for (size_t i = 0U; i + 1U < len; i += 2U) {
        const char pair[3] = {text[i], text[i + 1U], '\0'};
        out.data[out.len++] = static_cast<uint8_t>(strtoul(pair, nullptr, 16));
    }
    return out;
}

// ----------------------------------------------------------------------------
// Codes : nom JSON -> valeur du firmware
// ----------------------------------------------------------------------------

struct Code {
    const char* name;
    uint8_t value;
};

template <typename E>
constexpr uint8_t raw(E value) noexcept {
    return static_cast<uint8_t>(value);
}

constexpr std::array<Code, 2U> kFrameTypes = {{
    {"alert", raw(AlertFrameType::Alert)},
    {"heartbeat", raw(AlertFrameType::Heartbeat)},
}};
constexpr std::array<Code, bs::core::kAlertClassMax + 1U> kClasses = {{
    {"absent", raw(AlertClass::None)},
    {"dynamic", raw(AlertClass::Presence)},
    {"static", raw(AlertClass::VitalSign)},
    {"structural_knock", raw(AlertClass::StructuralKnock)},
    {"unknown", raw(AlertClass::Unknown)},
}};
constexpr std::array<Code, bs::core::kAlertStateMax + 1U> kStates = {{
    {"idle", raw(AlertState::Idle)},
    {"suspect", raw(AlertState::Suspect)},
    {"confirmed", raw(AlertState::Confirmed)},
}};
constexpr std::array<Code, 4U> kFlags = {{
    {"imu_stable", bs::core::kAlertFlagImuStable},
    {"ble_devices", bs::core::kAlertFlagBleDevices},
    {"radar_lost", bs::core::kAlertFlagRadarLost},
    {"piezo_shock", bs::core::kAlertFlagPiezoShock},
}};
constexpr std::array<Code, bs::core::kRfScanModeMax + 1U> kScanModes = {{
    {"fast", raw(RfScanMode::Fast)},
    {"full", raw(RfScanMode::Full)},
}};
constexpr std::array<Code, 5U> kScanFlags = {{
    {"full", bs::core::kRfScanFlagFull},
    {"ble_ok", bs::core::kRfScanFlagBleOk},
    {"wifi_ok", bs::core::kRfScanFlagWifiOk},
    {"from_qg", bs::core::kRfScanFlagFromQg},
    {"partial", bs::core::kRfScanFlagPartial},
}};

template <size_t N>
bool sameCodes(const char* name, const std::array<Code, N>& firmware) noexcept {
    const Json codes = section("codes")[name];
    for (const Code& code : firmware) {
        // Nom absent : valeur ajoutée au firmware, mais pas à la table ci-dessus.
        if (code.name == nullptr || codes[code.name].integer() != code.value) {
            return false;
        }
    }
    return codes.size() == N;
}

template <size_t N>
uint8_t allBits(const std::array<Code, N>& flags) noexcept {
    uint8_t bits = 0U;
    for (const Code& flag : flags) {
        bits = static_cast<uint8_t>(bits | flag.value);
    }
    return bits;
}

template <size_t N>
uint8_t codeOf(const std::array<Code, N>& codes, const Json& name) noexcept {
    for (const Code& code : codes) {
        if (name.is(code.name)) {
            return code.value;
        }
    }
    return 0xFFU; // jamais valide
}

void test_contract_codes(bs::test::SuiteContext& ctx) {
    BS_TEST_CHECK(ctx, sameCodes("frame_type", kFrameTypes));
    BS_TEST_CHECK(ctx, sameCodes("classification", kClasses));
    BS_TEST_CHECK(ctx, sameCodes("state", kStates));
    BS_TEST_CHECK(ctx, sameCodes("flags", kFlags));
    BS_TEST_CHECK(ctx, sameCodes("rf_scan_mode", kScanModes));
    BS_TEST_CHECK(ctx, sameCodes("rf_scan_flags", kScanFlags));
    // Aucun bit émis hors du contrat.
    BS_TEST_CHECK(ctx, allBits(kFlags) == bs::core::kAlertFlagMask);
    BS_TEST_CHECK(ctx, allBits(kScanFlags) == bs::core::kRfScanFlagMask);
}

void test_contract_limits(bs::test::SuiteContext& ctx) {
    const bs::core::ProbeEngineConfig engine{};
    const struct {
        const char* name;
        int64_t value;
    } firmware[] = {
        {"alert_frame_bytes", static_cast<int64_t>(bs::core::kAlertFrameSize)},
        {"message_text_bytes", static_cast<int64_t>(bs::core::kTacticalTextMax)},
        {"rf_rssi_none", bs::core::kRfRssiNone},
        {"rf_rssi_close_dbm", bs::core::kRfRssiCloseDbm},
        {"rf_wifi_channel_max", bs::core::kRfMaxWifiChannel},
        {"heartbeat_ms", engine.heartbeat_ms},
        {"alert_ms", engine.alert_cooldown_ms},
        {"message_dedup_ms", bs::hw::kTacticalDedupMs},
        {"rf_scan_cooldown_ms", bs::hw::kRfScanCooldownMs},
    };
    const Json limits = section("limits");
    for (const auto& limit : firmware) {
        ctx.current_name = limit.name;
        BS_TEST_CHECK(ctx, limits[limit.name].integer() == limit.value);
    }
    // La seconde émission d'un bilan part au plus tard à la fin de vie de la file.
    ctx.current_name = "rf_scan_result_dedup_ms";
    BS_TEST_CHECK(ctx, limits["rf_scan_result_dedup_ms"].integer() >
                           static_cast<int64_t>(bs::hw::kTacticalTtlMs));
    // Un seul battement perdu ne doit pas faire passer la Sonde pour muette.
    ctx.current_name = "silence_ms";
    BS_TEST_CHECK(ctx, limits["silence_ms"].integer() > 2 * static_cast<int64_t>(engine.heartbeat_ms));
}

// ----------------------------------------------------------------------------
// Trame d'alerte
// ----------------------------------------------------------------------------

AlertFrameV2 alertOf(const Json& data) noexcept {
    AlertFrameV2 f{};
    f.type = codeOf(kFrameTypes, data["frame_type"]);
    f.seq = static_cast<uint16_t>(data["seq"].integer());
    f.uptime_ms = static_cast<uint32_t>(data["uptime_ms"].integer());
    f.dist_cm = data["dist_cm"].isNull() ? bs::core::kAlertDistUnknown
                                         : static_cast<uint16_t>(data["dist_cm"].integer());
    f.piezo_shock = static_cast<uint16_t>(data["piezo_shock"].integer());
    f.tinyml_class = codeOf(kClasses, data["classification"]);
    f.tinyml_state = codeOf(kStates, data["state"]);
    f.confidence_pct = static_cast<uint8_t>(data["confidence_pct"].integer());
    f.flags = static_cast<uint8_t>(data["flags"].integer());
    f.radar_state = static_cast<uint8_t>(data["radar_state"].integer());
    f.ble_count = static_cast<uint8_t>(data["ble_count"].integer());
    f.node_id = static_cast<uint8_t>(data["node_id"].integer());
    return f;
}

// CRC et octets réservés mis à part. AlertFrameV2 n'a aucun octet de remplissage.
bool sameFields(AlertFrameV2 a, AlertFrameV2 b) noexcept {
    a.crc = b.crc = 0U;
    a.reserved = b.reserved = {};
    return memcmp(&a, &b, sizeof(a)) == 0;
}

void test_contract_alert_frames(bs::test::SuiteContext& ctx) {
    const Json frames = section("alert_frames");
    BS_TEST_CHECK(ctx, frames.size() > 0U);
    for (size_t i = 0U; i < frames.size(); ++i) {
        ctx.current_name = caseName("alert_frames", i);
        const Bytes wire = hexOf(frames.at(i)["hex"]);
        const AlertFrameV2 expected = alertOf(frames.at(i)["data"]);
        Bytes out{};
        BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(expected, out.data.data(), out.data.size()) ==
                               AlertFrameStatus::Ok);
        out.len = bs::core::kAlertFrameSize;
        BS_TEST_CHECK(ctx, out == wire);
        AlertFrameV2 decoded{};
        BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(wire.data.data(), wire.len, decoded) ==
                               AlertFrameStatus::Ok);
        BS_TEST_CHECK(ctx, sameFields(decoded, expected));
    }

    const Json tolerated = section("tolerated_alert_frames");
    BS_TEST_CHECK(ctx, tolerated.size() > 0U);
    for (size_t i = 0U; i < tolerated.size(); ++i) {
        ctx.current_name = caseName("tolerated_alert_frames", i);
        char model[40] = {};
        BS_TEST_CHECK(ctx, tolerated.at(i)["reads_as"].copyText(model, sizeof(model)) > 0U);
        const Bytes wire = hexOf(tolerated.at(i)["hex"]);
        AlertFrameV2 decoded{};
        BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(wire.data.data(), wire.len, decoded) ==
                               AlertFrameStatus::Ok);
        BS_TEST_CHECK(ctx, sameFields(decoded, alertOf(frames[model]["data"])));
    }
}

void test_contract_rejected_alert_frames(bs::test::SuiteContext& ctx) {
    const struct {
        const char* name;
        AlertFrameStatus status;
    } statuses[] = {
        {"BadLength", AlertFrameStatus::BadLength}, {"BadCrc", AlertFrameStatus::BadCrc},
        {"BadVersion", AlertFrameStatus::BadVersion}, {"BadType", AlertFrameStatus::BadType},
        {"BadField", AlertFrameStatus::BadField},
    };
    const Json frames = section("rejected_alert_frames");
    BS_TEST_CHECK(ctx, frames.size() > 0U);
    for (size_t i = 0U; i < frames.size(); ++i) {
        ctx.current_name = caseName("rejected_alert_frames", i);
        const Bytes wire = hexOf(frames.at(i)["hex"]);
        AlertFrameV2 decoded{};
        const AlertFrameStatus status =
            bs::core::decodeAlertFrame(wire.data.data(), wire.len, decoded);
        bool as_expected = false;
        for (const auto& known : statuses) {
            as_expected |= (known.status == status) && frames.at(i)["status"].is(known.name);
        }
        BS_TEST_CHECK(ctx, as_expected);
    }
}

// ----------------------------------------------------------------------------
// Sonde -> QG : messages tactiques et bilans RF
// ----------------------------------------------------------------------------

TacticalMsgFrame messageOf(const Json& data) noexcept {
    TacticalMsgFrame f{};
    char text[bs::core::kTacticalTextMax + 1U] = {};
    f.text_len = static_cast<uint8_t>(data["text"].copyText(text, sizeof(text)));
    memcpy(f.text.data(), text, f.text_len);
    f.node_id = static_cast<uint8_t>(data["node_id"].integer());
    f.msg_seq = static_cast<uint8_t>(data["msg_seq"].integer());
    return f;
}

RfScanFrame scanOf(const Json& data) noexcept {
    const auto flag = [](bool on, uint8_t bit) { return on ? bit : uint8_t{0U}; };
    const auto rssi = [&data](const char* name) {
        return data[name].isNull() ? bs::core::kRfRssiNone
                                   : static_cast<int8_t>(data[name].integer());
    };
    const auto count = [&data](const char* name) {
        return static_cast<uint8_t>(data[name].integer());
    };
    RfScanFrame f{};
    f.node_id = count("node_id");
    f.scan_seq = count("scan_seq");
    f.flags = static_cast<uint8_t>(
        flag(data["mode"].is("full"), bs::core::kRfScanFlagFull) |
        flag(data["ble_ok"].isTrue(), bs::core::kRfScanFlagBleOk) |
        flag(data["wifi_ok"].isTrue(), bs::core::kRfScanFlagWifiOk) |
        flag(data["triggered_by"].is("qg"), bs::core::kRfScanFlagFromQg) |
        flag(data["partial"].isTrue(), bs::core::kRfScanFlagPartial));
    f.duration_s = count("duration_s");
    f.ble_count = count("ble_count");
    f.ble_close_count = count("ble_close_count");
    f.ble_max_rssi = rssi("ble_max_rssi");
    f.wifi_clients = count("wifi_clients");
    f.wifi_close_clients = count("wifi_close_clients");
    f.wifi_max_rssi = rssi("wifi_max_rssi");
    f.wifi_aps = count("wifi_aps");
    f.channels_scanned = count("channels_scanned");
    return f;
}

void test_contract_uplink(bs::test::SuiteContext& ctx) {
    const Json cases = section("uplink");
    BS_TEST_CHECK(ctx, cases.size() > 0U);
    for (size_t i = 0U; i < cases.size(); ++i) {
        ctx.current_name = caseName("uplink", i);
        const Json data = cases.at(i)["data"];
        const Bytes lora = hexOf(cases.at(i)["lora"]);
        const int16_t rssi_dbm = static_cast<int16_t>(data["rssi"].integer());
        const int8_t snr_qdb = static_cast<int8_t>(data["snr"].number() * 4.0);
        Bytes out{};
        Bytes relay{};
        if (cases.at(i)["type"].is("operator_message")) {
            BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(messageOf(data), out.data.data(),
                                                           out.data.size(), out.len) ==
                                   TacticalMsgStatus::Ok);
            BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(lora.data.data(), lora.len) ==
                                   bs::core::LoraPayloadKind::TacticalMsg);
            relay.len = bs::core::encodeTacticalRelay(lora.data.data(), lora.len, rssi_dbm, snr_qdb,
                                                      relay.data.data(), relay.data.size());
        } else {
            BS_TEST_CHECK(ctx, cases.at(i)["type"].is("rf_scan_result"));
            BS_TEST_CHECK(ctx, bs::core::encodeRfScanFrame(scanOf(data), out.data.data(),
                                                           out.data.size()) ==
                                   RfScanFrameStatus::Ok);
            out.len = bs::core::kRfScanFrameSize;
            BS_TEST_CHECK(ctx, bs::core::isRfScanFrame(lora.data.data(), lora.len));
            relay.len = bs::core::encodeRfScanRelay(lora.data.data(), lora.len, rssi_dbm, snr_qdb,
                                                    relay.data.data(), relay.data.size());
        }
        BS_TEST_CHECK(ctx, out == lora);
        BS_TEST_CHECK(ctx, relay == hexOf(cases.at(i)["usb"]));
    }
}

// ----------------------------------------------------------------------------
// Lignes USB : QG -> Passerelle -> Sonde, et téléphone -> Sonde
// ----------------------------------------------------------------------------

// Ce que les deux analyseurs retiennent d'une ligne : ils lisent les mêmes octets, comme
// dans main.cpp.
struct UsbLine {
    TacticalMsgFrame message{}; // text_len nul : pas un message
    bool is_scan = false;
    RfScanMode mode = RfScanMode::Fast;
};

UsbLine readLine(const Json& line) noexcept {
    UsbLine read{};
    char text[64] = {};
    const size_t len = line.copyText(text, sizeof(text));
    bs::core::TacticalCommandParser messages;
    bs::core::RfScanCommandParser scans;
    for (size_t i = 0U; i < len; ++i) {
        const uint8_t byte = static_cast<uint8_t>(text[i]);
        if (messages.feed(byte, 0U)) {
            read.message.text_len = messages.textLen();
            memcpy(read.message.text.data(), messages.text(), messages.textLen());
        }
        if (scans.feed(byte, 0U)) {
            read.is_scan = true;
            read.mode = scans.mode();
        }
    }
    return read;
}

// Chaque ligne écrite sur l'USB de la Passerelle devient la trame LoRa du contrat.
void checkGatewayLines(bs::test::SuiteContext& ctx, const char* commands) {
    const Json cases = section(commands);
    size_t transmitted = 0U;
    for (size_t i = 0U; i < cases.size(); ++i) {
        const Json line = cases.at(i)["usb_line"];
        if (line.missing()) {
            continue; // commande traitée par la Station seule
        }
        ctx.current_name = caseName(commands, i);
        const Bytes lora = hexOf(cases.at(i)["lora"]);
        const uint8_t seq = lora.data[3]; // compteur de la Passerelle
        UsbLine read = readLine(line);
        Bytes out{};
        if (read.is_scan) {
            const RfScanCmdFrame cmd{bs::core::kRfScanBroadcastNode, seq, raw(read.mode), 0U};
            BS_TEST_CHECK(ctx, bs::core::encodeRfScanCmd(cmd, out.data.data(), out.data.size()) ==
                                   RfScanFrameStatus::Ok);
            out.len = bs::core::kRfScanCmdFrameSize;
            BS_TEST_CHECK(ctx, bs::core::isRfScanCmd(lora.data.data(), lora.len));
        } else {
            read.message.magic[1] = bs::core::kTacticalDownMagic1;
            read.message.node_id = bs::core::kTacticalBroadcastNode;
            read.message.msg_seq = seq;
            BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(read.message, out.data.data(),
                                                           out.data.size(), out.len) ==
                                   TacticalMsgStatus::Ok);
            TacticalMsgFrame decoded{};
            BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(lora.data.data(), lora.len, decoded,
                                                           TacticalDirection::QgToProbe) ==
                                   TacticalMsgStatus::Ok);
        }
        BS_TEST_CHECK(ctx, out == lora);
        ++transmitted;
    }
    BS_TEST_CHECK(ctx, transmitted > 0U);
}

void test_contract_app_commands(bs::test::SuiteContext& ctx) {
    checkGatewayLines(ctx, "app_commands");
    checkGatewayLines(ctx, "retired_commands");
}

void test_contract_phone_lines(bs::test::SuiteContext& ctx) {
    const Json lines = section("phone_lines");
    // « MSG: » devient la trame FE 4D du contrat.
    const Json message = section("uplink")["operator_message"];
    UsbLine read = readLine(lines["operator_message"]);
    read.message.node_id = static_cast<uint8_t>(message["data"]["node_id"].integer());
    read.message.msg_seq = static_cast<uint8_t>(message["data"]["msg_seq"].integer());
    Bytes out{};
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(read.message, out.data.data(), out.data.size(),
                                                   out.len) == TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, out == hexOf(message["lora"]));

    read = readLine(lines["rf_scan_fast"]);
    BS_TEST_CHECK(ctx, read.is_scan && read.mode == RfScanMode::Fast);
    read = readLine(lines["rf_scan_full"]);
    BS_TEST_CHECK(ctx, read.is_scan && read.mode == RfScanMode::Full);

    // L'analyseur « MUTE: » est dans main.cpp, lié à Arduino : il ne compile pas ici. Nous
    // vérifions au moins qu'il connaît le nom de chaque capteur.
    BS_TEST_CHECK(ctx, readFile(kMainPath, g_main));
    char* parser = strstr(g_main.data(), "void applyMuteLine() {");
    BS_TEST_CHECK(ctx, parser != nullptr);
    char* parser_end = strstr(parser, "\n}");
    BS_TEST_CHECK(ctx, parser_end != nullptr);
    *parser_end = '\0';
    BS_TEST_CHECK(ctx, strstr(parser, "\"MUTE:\"") != nullptr);
    size_t mutes = 0U;
    for (size_t i = 0U; i < lines.size(); ++i) {
        char text[64] = {};
        (void)lines.at(i).copyText(text, sizeof(text));
        char sensor[16] = {};
        char value = '\0';
        char end = '\0';
        if (sscanf(text, "MUTE:%13[A-Z]=%c%c", sensor, &value, &end) != 3) {
            continue;
        }
        ctx.current_name = caseName("phone_lines", i);
        char quoted[20] = {};
        snprintf(quoted, sizeof(quoted), "\"%s\"", sensor);
        BS_TEST_CHECK(ctx, strstr(parser, quoted) != nullptr);
        BS_TEST_CHECK(ctx, (value == '0' || value == '1') && end == '\n');
        ++mutes;
    }
    BS_TEST_CHECK(ctx, mutes > 0U);
}

} // namespace

int run_contract_tests() noexcept {
    if (!readFile(kContractPath, g_contract)) {
        printf("[FAIL] contract: %s illisible, lancer les tests depuis la racine du depot\n",
               kContractPath);
        return 1;
    }
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "contract_codes", test_contract_codes);
    bs::test::runTestCase(ctx, "contract_limits", test_contract_limits);
    bs::test::runTestCase(ctx, "contract_alert_frames", test_contract_alert_frames);
    bs::test::runTestCase(ctx, "contract_rejected_alert_frames", test_contract_rejected_alert_frames);
    bs::test::runTestCase(ctx, "contract_uplink", test_contract_uplink);
    bs::test::runTestCase(ctx, "contract_app_commands", test_contract_app_commands);
    bs::test::runTestCase(ctx, "contract_phone_lines", test_contract_phone_lines);
    return ctx.failures;
}
