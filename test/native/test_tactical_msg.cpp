#include <stddef.h>
#include <string.h>

#include <array>

#include "config.h"
#include "core/alert_frame.h"
#include "core/tactical_msg.h"
#include "test_harness.h"

namespace {

using bs::core::LoraPayloadKind;
using bs::core::LoraTurnTaking;
using bs::core::TacticalCommandParser;
using bs::core::TacticalDedup;
using bs::core::TacticalDirection;
using bs::core::TacticalMsgFrame;
using bs::core::TacticalMsgStatus;
using bs::core::TacticalTxQueue;
using Wire = std::array<uint8_t, bs::core::kTacticalMsgMaxSize>;

// « Victime localisée » : 18 octets UTF-8 (é = C3 A9).
constexpr char kVictim[] = "Victime localis\xC3\xA9" "e";

const uint8_t* bytes(const char* text) noexcept {
    return reinterpret_cast<const uint8_t*>(text);
}

TacticalMsgFrame makeMsg(const char* text, uint8_t node = 7U, uint8_t seq = 42U) noexcept {
    TacticalMsgFrame f{};
    f.node_id = node;
    f.msg_seq = seq;
    f.text_len = static_cast<uint8_t>(strlen(text));
    memcpy(f.text.data(), text, f.text_len);
    return f;
}

// Sens QG -> Sonde (FE 4E) ; cible 0x00 = toutes les Sondes.
TacticalMsgFrame makeDown(const char* text, uint8_t node = 0U, uint8_t seq = 42U) noexcept {
    TacticalMsgFrame f = makeMsg(text, node, seq);
    f.magic[1] = bs::core::kTacticalDownMagic1;
    return f;
}

size_t encode(const TacticalMsgFrame& f, Wire& out) noexcept {
    size_t len = 0U;
    return (bs::core::encodeTacticalMsg(f, out.data(), out.size(), len) == TacticalMsgStatus::Ok)
               ? len
               : 0U;
}

// Recalcule le CRC après altération volontaire (simule un émetteur fautif).
void reseal(Wire& buf, size_t len) noexcept {
    const uint16_t crc = bs::core::crc16CcittFalse(buf.data(), len - 2U);
    buf[len - 2U] = static_cast<uint8_t>(crc & 0xFFU);
    buf[len - 1U] = static_cast<uint8_t>(crc >> 8U);
}

void test_tactical_msg_round_trip_and_wire_layout(bs::test::SuiteContext& ctx) {
    Wire buf{};
    const size_t len = encode(makeMsg(kVictim), buf);
    BS_TEST_CHECK(ctx, len == 5U + 18U + 2U);
    BS_TEST_CHECK(ctx, buf[0] == 0xFEU && buf[1] == 0x4DU);
    BS_TEST_CHECK(ctx, buf[2] == 7U && buf[3] == 42U && buf[4] == 18U);
    BS_TEST_CHECK(ctx, memcmp(&buf[5], kVictim, 18U) == 0);
    const uint16_t crc = bs::core::crc16CcittFalse(buf.data(), 23U);
    BS_TEST_CHECK(ctx, buf[23] == (crc & 0xFFU) && buf[24] == (crc >> 8U));
    // Vecteur de référence partagé avec station/test_station.py (TACTICAL_GOLDEN).
    const uint8_t golden[] = {0xFEU, 0x4DU, 0x07U, 0x2AU, 0x12U, 'V', 'i', 'c', 't', 'i', 'm',
                              'e', ' ', 'l', 'o', 'c', 'a', 'l', 'i', 's', 0xC3U, 0xA9U, 'e',
                              0x29U, 0x8BU};
    BS_TEST_CHECK(ctx, sizeof(golden) == len && memcmp(buf.data(), golden, len) == 0);

    TacticalMsgFrame out{};
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), len, out) == TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, out.node_id == 7U && out.msg_seq == 42U && out.text_len == 18U);
    BS_TEST_CHECK(ctx, memcmp(out.text.data(), kVictim, 18U) == 0);
    BS_TEST_CHECK(ctx, out.crc == crc);
    BS_TEST_CHECK(ctx, out.magic[0] == 0xFEU && out.magic[1] == 0x4DU);

    // Texte maximal : 48 octets -> 55 octets sur l'air.
    char full[49];
    memset(full, 'A', 48U);
    full[48] = '\0';
    BS_TEST_CHECK(ctx, encode(makeMsg(full), buf) == bs::core::kTacticalMsgMaxSize);
}

void test_tactical_msg_invalid_crc_rejected(bs::test::SuiteContext& ctx) {
    Wire buf{};
    const size_t len = encode(makeMsg("Besoin medical"), buf);
    BS_TEST_CHECK(ctx, len > 0U);

    TacticalMsgFrame out = makeMsg("intact", 1U, 1U);
    Wire bad = buf;
    bad[6] ^= 0x01U; // texte altéré, CRC d'origine
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadCrc);
    bad = buf;
    bad[len - 1U] ^= 0x80U; // CRC altéré
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadCrc);
    bad = buf;
    bad[3] ^= 0x01U; // msg_seq altéré
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadCrc);
    // `out` n'est jamais modifié par un échec.
    BS_TEST_CHECK(ctx, out.node_id == 1U && out.msg_seq == 1U && out.text_len == 6U);
}

void test_tactical_msg_invalid_fields_rejected(bs::test::SuiteContext& ctx) {
    Wire buf{};
    const size_t len = encode(makeMsg("Acces bloque"), buf);
    TacticalMsgFrame out{};
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(nullptr, len, out) == TacticalMsgStatus::NullBuffer);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), 7U, out) == TacticalMsgStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), 56U, out) == TacticalMsgStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), len - 1U, out) == TacticalMsgStatus::BadLength);

    Wire bad = buf;
    bad[1] = 0x52U; // magic de l'enveloppe USB, pas d'une trame LoRa
    reseal(bad, len);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadMagic);
    bad = buf;
    bad[4] = 0U;
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadTextLen);
    bad[4] = 49U;
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadTextLen);
    bad = buf;
    bad[5] = 0xFEU; // jamais en UTF-8
    reseal(bad, len);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadText);
    bad = buf;
    bad[6] = '\n'; // caractère de contrôle
    reseal(bad, len);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out) == TacticalMsgStatus::BadText);

    // Encodeur : mêmes règles.
    size_t n = 0U;
    TacticalMsgFrame f = makeMsg("ok");
    f.text_len = 0U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, buf.data(), buf.size(), n) == TacticalMsgStatus::BadTextLen);
    f.text_len = 49U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, buf.data(), buf.size(), n) == TacticalMsgStatus::BadTextLen);
    f = makeMsg("\xC3"); // séquence tronquée
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, buf.data(), buf.size(), n) == TacticalMsgStatus::BadText);
    f = makeMsg("ok");
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, buf.data(), 8U, n) == TacticalMsgStatus::BadLength);
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, nullptr, 64U, n) == TacticalMsgStatus::NullBuffer);
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, buf.data(), 9U, n) == TacticalMsgStatus::Ok && n == 9U);
}

void test_tactical_text_truncated_on_utf8_boundary(bs::test::SuiteContext& ctx) {
    std::array<uint8_t, 160> in{};
    std::array<uint8_t, bs::core::kTacticalTextMax> out{};
    const size_t cap = out.size();

    // 47 'a' + é (2 octets) : é ne tient pas entier -> 47 octets.
    memset(in.data(), 'a', 47U);
    in[47] = 0xC3U;
    in[48] = 0xA9U;
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(in.data(), 49U, out.data(), cap) == 47U);
    // 46 'a' + é : tient exactement -> 48 octets.
    in[46] = 0xC3U;
    in[47] = 0xA9U;
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(in.data(), 48U, out.data(), cap) == 48U);
    BS_TEST_CHECK(ctx, out[46] == 0xC3U && out[47] == 0xA9U);
    // 46 'a' + € (3 octets) -> 46 ; 45 'a' + € -> 48.
    memset(in.data(), 'a', 46U);
    in[46] = 0xE2U;
    in[47] = 0x82U;
    in[48] = 0xACU;
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(in.data(), 49U, out.data(), cap) == 46U);
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(&in[1], 48U, out.data(), cap) == 48U);
    // Emoji 4 octets à cheval sur la limite.
    memset(in.data(), 'a', 46U);
    in[46] = 0xF0U;
    in[47] = 0x9FU;
    in[48] = 0x9AU;
    in[49] = 0x91U;
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(in.data(), 50U, out.data(), cap) == 46U);

    // Entrée longue accentuée : résultat <= 48 octets et toujours valide.
    for (size_t i = 0U; i + 1U < in.size(); i += 2U) {
        in[i] = 0xC3U;
        in[i + 1U] = 0xA9U;
    }
    const size_t n = bs::core::copyTacticalText(in.data(), in.size(), out.data(), cap);
    BS_TEST_CHECK(ctx, n == 48U);
    BS_TEST_CHECK(ctx, bs::core::isValidTacticalText(out.data(), n));

    // Nettoyage : espaces de tête/fin, contrôles, octets invalides.
    const char* raw = "  \tZone\ts\xC3\xA9" "cur\xFF" "e  \x01 ";
    const size_t m = bs::core::copyTacticalText(bytes(raw), strlen(raw), out.data(), cap);
    const char* expected = "Zone s\xC3\xA9" "cur?e";
    BS_TEST_CHECK(ctx, m == strlen(expected) && memcmp(out.data(), expected, m) == 0);
    BS_TEST_CHECK(ctx, bs::core::isValidTacticalText(out.data(), m));
    // Surrogate UTF-16 encodé (ED A0 80) : invalide.
    const uint8_t surrogate[] = {0xEDU, 0xA0U, 0x80U};
    BS_TEST_CHECK(ctx, !bs::core::isValidTacticalText(surrogate, sizeof(surrogate)));
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(bytes("   "), 3U, out.data(), cap) == 0U);
    BS_TEST_CHECK(ctx, bs::core::copyTacticalText(nullptr, 3U, out.data(), cap) == 0U);
}

void test_tactical_and_alert_frames_never_ambiguous(bs::test::SuiteContext& ctx) {
    // Un texte de 17 octets produit une trame de 24 octets dont le CRC couvre aussi
    // les octets 0..21 : le CRC seul ne suffit pas, le magic tranche.
    Wire buf{};
    const char* text17 = "Zone securisee 3"; // 16 octets
    char seventeen[18];
    memcpy(seventeen, text17, 16U);
    seventeen[16] = '!';
    seventeen[17] = '\0';
    const size_t len = encode(makeMsg(seventeen), buf);
    BS_TEST_CHECK(ctx, len == bs::core::kAlertFrameSize);
    BS_TEST_CHECK(ctx, bs::core::verifyAlertFrameCrc(buf.data(), len));
    bs::core::AlertFrameV2 alert{};
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(buf.data(), len, alert) ==
                           bs::core::AlertFrameStatus::BadVersion);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(buf.data(), len) == LoraPayloadKind::TacticalMsg);

    // Toutes les longueurs de texte sont reconnues comme messages.
    char text[49];
    for (uint8_t n = 1U; n <= bs::core::kTacticalTextMax; ++n) {
        memset(text, 'x', n);
        text[n] = '\0';
        const size_t l = encode(makeMsg(text), buf);
        BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(buf.data(), l) == LoraPayloadKind::TacticalMsg);
    }

    // Une Trame d'alerte reste une Trame d'alerte, jamais un message.
    bs::core::AlertFrameV2 f{};
    f.type = static_cast<uint8_t>(bs::core::AlertFrameType::Alert);
    f.node_id = 7U;
    std::array<uint8_t, bs::core::kAlertFrameSize> af{};
    BS_TEST_CHECK(ctx, bs::core::encodeAlertFrame(f, af.data(), af.size()) == bs::core::AlertFrameStatus::Ok);
    BS_TEST_CHECK(ctx, af[0] != bs::core::kTacticalMagic0);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(af.data(), af.size()) == LoraPayloadKind::AlertFrame);
    TacticalMsgFrame msg{};
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(af.data(), af.size(), msg) == TacticalMsgStatus::BadMagic);

    // Message altéré ou bruit : rien n'est relayé.
    encode(makeMsg("Victime"), buf);
    buf[6] ^= 0x20U;
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(buf.data(), 14U) == LoraPayloadKind::Invalid);
    af[5] ^= 0x01U;
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(af.data(), af.size()) == LoraPayloadKind::Invalid);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(nullptr, 24U) == LoraPayloadKind::Invalid);
}

void test_tactical_relay_envelope(bs::test::SuiteContext& ctx) {
    Wire frame{};
    const size_t len = encode(makeMsg(kVictim, 3U, 200U), frame);
    std::array<uint8_t, bs::core::kTacticalRelayMaxSize> out{};
    const size_t n = bs::core::encodeTacticalRelay(frame.data(), len, -97, -22, out.data(), out.size());
    BS_TEST_CHECK(ctx, n == 5U + len);
    BS_TEST_CHECK(ctx, out[0] == 0xFEU && out[1] == 0x52U);
    BS_TEST_CHECK(ctx, out[2] == 0x9FU && out[3] == 0xFFU); // -97 en int16 LE
    BS_TEST_CHECK(ctx, out[4] == 0xEAU);                    // -22 quarts de dB = -5,5 dB
    BS_TEST_CHECK(ctx, memcmp(&out[5], frame.data(), len) == 0);
    // Le premier octet n'est jamais la version d'une Trame d'alerte.
    BS_TEST_CHECK(ctx, out[0] != bs::core::kAlertFrameVersion);

    // Trame invalide ou tampon trop petit : rien n'est écrit.
    frame[6] ^= 0x01U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalRelay(frame.data(), len, -97, 0, out.data(), out.size()) == 0U);
    frame[6] ^= 0x01U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalRelay(frame.data(), len, -97, 0, out.data(), len) == 0U);
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalRelay(frame.data(), len, -97, 0, nullptr, 64U) == 0U);
}

bool feedLine(TacticalCommandParser& p, const char* line, uint32_t now_ms) noexcept {
    bool ready = false;
    for (size_t i = 0U; line[i] != '\0'; ++i) {
        ready = p.feed(static_cast<uint8_t>(line[i]), now_ms);
    }
    return ready;
}

void test_tactical_command_parser(bs::test::SuiteContext& ctx) {
    TacticalCommandParser p(1000U);
    BS_TEST_CHECK(ctx, feedLine(p, "MSG:Zone s\xC3\xA9" "curis\xC3\xA9" "e\n", 0U));
    BS_TEST_CHECK(ctx, p.textLen() == 16U);
    BS_TEST_CHECK(ctx, memcmp(p.text(), "Zone s\xC3\xA9" "curis\xC3\xA9" "e", 16U) == 0);

    BS_TEST_CHECK(ctx, feedLine(p, "MSG:Besoin medical\r\n", 10U));
    BS_TEST_CHECK(ctx, p.textLen() == 14U);

    // Préfixe inconnu, texte vide ou blanc : ignorés et comptés.
    BS_TEST_CHECK(ctx, !feedLine(p, "PING\n", 20U));
    BS_TEST_CHECK(ctx, !feedLine(p, "MSG:\n", 30U));
    BS_TEST_CHECK(ctx, !feedLine(p, "MSG:   \t \n", 40U));
    BS_TEST_CHECK(ctx, !feedLine(p, "msg:minuscule\n", 50U));
    BS_TEST_CHECK(ctx, !feedLine(p, "\n\n", 60U)); // lignes vides : non comptées
    BS_TEST_CHECK(ctx, p.ignoredLines() == 4U);

    // Ligne trop longue : texte tronqué à 48 octets, sans déborder.
    char longLine[220];
    memcpy(longLine, "MSG:", 4U);
    memset(&longLine[4], 'z', 200U);
    longLine[204] = '\n';
    longLine[205] = '\0';
    BS_TEST_CHECK(ctx, feedLine(p, longLine, 70U));
    BS_TEST_CHECK(ctx, p.textLen() == bs::core::kTacticalTextMax);

    // Ligne interrompue (câble arraché) : abandonnée après le délai d'inactivité.
    BS_TEST_CHECK(ctx, !feedLine(p, "MSG:abc", 100U));
    BS_TEST_CHECK(ctx, feedLine(p, "MSG:def\n", 1101U));
    BS_TEST_CHECK(ctx, p.textLen() == 3U && memcmp(p.text(), "def", 3U) == 0);
    // Sans délai, la ligne se poursuit normalement.
    BS_TEST_CHECK(ctx, !feedLine(p, "MSG:ab", 2000U));
    BS_TEST_CHECK(ctx, feedLine(p, "cd\n", 2500U));
    BS_TEST_CHECK(ctx, p.textLen() == 4U && memcmp(p.text(), "abcd", 4U) == 0);
}

void test_tactical_tx_queue_repeat_capacity_ttl(bs::test::SuiteContext& ctx) {
    Wire a{};
    Wire b{};
    Wire c{};
    const size_t la = encode(makeMsg("A", 1U, 1U), a);
    const size_t lb = encode(makeMsg("BB", 1U, 2U), b);
    const size_t lc = encode(makeMsg("CCC", 1U, 3U), c);

    // Envoi initial immédiat puis une seule répétition, 400 ms après le départ TX.
    TacticalTxQueue q(400U, 15000U);
    size_t len = 0U;
    BS_TEST_CHECK(ctx, q.empty() && q.due(0U, len) == nullptr);
    BS_TEST_CHECK(ctx, q.push(a.data(), la, 1000U));
    const uint8_t* first = q.due(1000U, len);
    BS_TEST_CHECK(ctx, first != nullptr && len == la && memcmp(first, a.data(), la) == 0);
    q.markSent(1000U);
    BS_TEST_CHECK(ctx, q.size() == 1U);
    BS_TEST_CHECK(ctx, q.due(1399U, len) == nullptr);
    const uint8_t* repeat = q.due(1400U, len);
    BS_TEST_CHECK(ctx, repeat != nullptr && memcmp(repeat, a.data(), la) == 0); // même msg_seq
    q.markSent(1400U);
    BS_TEST_CHECK(ctx, q.empty() && q.due(5000U, len) == nullptr);
    // markSent sans due() préalable : sans effet.
    q.markSent(5000U);
    BS_TEST_CHECK(ctx, q.empty());

    // Radio occupée : la trame attend (due() sans markSent ne consomme rien).
    BS_TEST_CHECK(ctx, q.push(a.data(), la, 6000U));
    BS_TEST_CHECK(ctx, q.due(6000U, len) != nullptr);
    BS_TEST_CHECK(ctx, q.due(6500U, len) != nullptr && q.size() == 1U);

    // FIFO et capacité 2 : un 3e message est refusé tant que rien n'est parti.
    BS_TEST_CHECK(ctx, q.push(b.data(), lb, 6600U));
    BS_TEST_CHECK(ctx, !q.push(c.data(), lc, 6700U));
    BS_TEST_CHECK(ctx, q.dropped() == 1U && q.size() == 2U);
    const uint8_t* oldest = q.due(6700U, len);
    BS_TEST_CHECK(ctx, oldest != nullptr && len == la);
    q.markSent(6700U);
    // A émis une fois : sa répétition cède la place au nouveau message C.
    BS_TEST_CHECK(ctx, q.push(c.data(), lc, 6800U));
    BS_TEST_CHECK(ctx, q.size() == 2U && q.dropped() == 1U);
    const uint8_t* next = q.due(6800U, len);
    BS_TEST_CHECK(ctx, next != nullptr && len == lb); // B (plus ancien que C)
    q.markSent(6800U);
    next = q.due(6800U, len);
    BS_TEST_CHECK(ctx, next != nullptr && len == lc);

    // TTL : un message jamais parti expire et n'est plus émis.
    TacticalTxQueue t(400U, 15000U);
    BS_TEST_CHECK(ctx, t.push(a.data(), la, 0U));
    BS_TEST_CHECK(ctx, t.due(15000U, len) != nullptr);
    BS_TEST_CHECK(ctx, t.due(15001U, len) == nullptr);
    BS_TEST_CHECK(ctx, t.expired() == 1U && t.empty());

    // Entrées invalides refusées ; passage de 0xFFFFFFFF ms sans incident.
    BS_TEST_CHECK(ctx, !t.push(nullptr, 8U, 0U));
    BS_TEST_CHECK(ctx, !t.push(a.data(), 0U, 0U));
    BS_TEST_CHECK(ctx, !t.push(a.data(), bs::core::kTacticalMsgMaxSize + 1U, 0U));
    BS_TEST_CHECK(ctx, t.push(a.data(), la, 0xFFFFFF00UL));
    BS_TEST_CHECK(ctx, t.due(0xFFFFFF00UL, len) != nullptr);
    t.markSent(0xFFFFFF00UL);
    BS_TEST_CHECK(ctx, t.due(0x00000080UL, len) == nullptr); // +384 ms
    BS_TEST_CHECK(ctx, t.due(0x00000090UL, len) != nullptr); // +400 ms
}

// « Évacuez la zone » : 16 octets UTF-8 (É = C3 89).
constexpr char kEvacuate[] = "\xC3\x89" "vacuez la zone";

void test_tactical_down_round_trip_and_golden(bs::test::SuiteContext& ctx) {
    Wire buf{};
    const size_t len = encode(makeDown(kEvacuate), buf);
    // Vecteur de référence partagé avec station/test_station.py et app/test (DOWN_GOLDEN).
    const uint8_t golden[] = {0xFEU, 0x4EU, 0x00U, 0x2AU, 0x10U, 0xC3U, 0x89U, 'v', 'a', 'c',
                              'u', 'e', 'z', ' ', 'l', 'a', ' ', 'z', 'o', 'n', 'e',
                              0x4DU, 0x6DU};
    BS_TEST_CHECK(ctx, len == sizeof(golden) && memcmp(buf.data(), golden, len) == 0);
    const uint16_t crc = bs::core::crc16CcittFalse(buf.data(), len - 2U);
    BS_TEST_CHECK(ctx, crc == 0x6D4DU);

    TacticalMsgFrame out{};
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), len, out,
                                                   TacticalDirection::QgToProbe) ==
                           TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, out.magic[0] == 0xFEU && out.magic[1] == 0x4EU);
    BS_TEST_CHECK(ctx, out.node_id == bs::core::kTacticalBroadcastNode);
    BS_TEST_CHECK(ctx, out.msg_seq == 42U && out.text_len == 16U && out.crc == crc);
    BS_TEST_CHECK(ctx, memcmp(out.text.data(), kEvacuate, 16U) == 0);
    // Ré-encodage à l'identique depuis la trame décodée (magic conservé).
    Wire again{};
    BS_TEST_CHECK(ctx, encode(out, again) == len && memcmp(again.data(), golden, len) == 0);

    // Sonde ciblée et texte maximal (48 octets -> 55 octets sur l'air).
    char full[49];
    memset(full, 'B', 48U);
    full[48] = '\0';
    const size_t max_len = encode(makeDown(full, 1U, 255U), buf);
    BS_TEST_CHECK(ctx, max_len == bs::core::kTacticalMsgMaxSize);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(buf.data(), max_len, out,
                                                   TacticalDirection::QgToProbe) ==
                           TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, out.node_id == 1U && out.msg_seq == 255U && out.text_len == 48U);
}

void test_tactical_down_invalid_crc_rejected(bs::test::SuiteContext& ctx) {
    Wire buf{};
    const size_t len = encode(makeDown("Restez en position"), buf);
    BS_TEST_CHECK(ctx, len == 25U);
    TacticalMsgFrame out = makeMsg("intact", 1U, 1U);
    const size_t corrupt[] = {2U, 3U, 7U, len - 2U, len - 1U};
    for (size_t index : corrupt) {
        Wire bad = buf;
        bad[index] ^= 0x01U;
        BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out,
                                                       TacticalDirection::QgToProbe) ==
                               TacticalMsgStatus::BadCrc);
        BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(bad.data(), len) == LoraPayloadKind::Invalid);
    }
    BS_TEST_CHECK(ctx, out.node_id == 1U && out.msg_seq == 1U && out.text_len == 6U);
    // Texte invalide malgré un CRC recalculé.
    Wire bad = buf;
    bad[6] = 0x07U;
    reseal(bad, len);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(bad.data(), len, out,
                                                   TacticalDirection::QgToProbe) ==
                           TacticalMsgStatus::BadText);
}

void test_tactical_directions_and_alert_never_confused(bs::test::SuiteContext& ctx) {
    Wire up{};
    Wire down{};
    const size_t lu = encode(makeMsg("Victime"), up);
    const size_t ld = encode(makeDown("Victime"), down);
    BS_TEST_CHECK(ctx, lu == ld && up[1] == 0x4DU && down[1] == 0x4EU);
    TacticalMsgFrame out{};
    // Chaque décodeur n'accepte que son sens (même texte, même structure).
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(up.data(), lu, out) == TacticalMsgStatus::Ok);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(down.data(), ld, out) == TacticalMsgStatus::BadMagic);
    BS_TEST_CHECK(ctx, bs::core::decodeTacticalMsg(up.data(), lu, out, TacticalDirection::QgToProbe) ==
                           TacticalMsgStatus::BadMagic);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(up.data(), lu) == LoraPayloadKind::TacticalMsg);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(down.data(), ld) == LoraPayloadKind::TacticalDown);

    // Une trame FE 4E n'est jamais relayée vers la Station.
    std::array<uint8_t, bs::core::kTacticalRelayMaxSize> relay{};
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalRelay(down.data(), ld, -90, 0, relay.data(), relay.size()) == 0U);
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalRelay(up.data(), lu, -90, 0, relay.data(), relay.size()) == lu + 5U);

    // 17 octets de texte : 24 octets au CRC valide, mais jamais une Trame d'alerte.
    const size_t l17 = encode(makeDown("Zone securisee 3!"), down);
    BS_TEST_CHECK(ctx, l17 == bs::core::kAlertFrameSize);
    BS_TEST_CHECK(ctx, bs::core::verifyAlertFrameCrc(down.data(), l17));
    bs::core::AlertFrameV2 alert{};
    BS_TEST_CHECK(ctx, bs::core::decodeAlertFrame(down.data(), l17, alert) ==
                           bs::core::AlertFrameStatus::BadVersion);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(down.data(), l17) == LoraPayloadKind::TacticalDown);

    // Toutes les longueurs FE 4E sont reconnues comme messages descendants.
    char text[49];
    for (uint8_t n = 1U; n <= bs::core::kTacticalTextMax; ++n) {
        memset(text, 'y', n);
        text[n] = '\0';
        const size_t l = encode(makeDown(text), down);
        BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(down.data(), l) == LoraPayloadKind::TacticalDown);
    }

    // Autre magic FE xx (même CRC valide sur 24 octets) : rejeté, jamais une alerte.
    const size_t l24 = encode(makeMsg("Zone securisee 3!"), up);
    up[1] = 0x4FU;
    reseal(up, l24);
    BS_TEST_CHECK(ctx, bs::core::classifyLoraPayload(up.data(), l24) == LoraPayloadKind::Invalid);
    // Encodeur : magic inconnu refusé.
    TacticalMsgFrame f = makeMsg("ok");
    f.magic[1] = 0x52U;
    size_t n = 0U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, down.data(), down.size(), n) == TacticalMsgStatus::BadMagic);
    f = makeMsg("ok");
    f.magic[0] = 0x02U;
    BS_TEST_CHECK(ctx, bs::core::encodeTacticalMsg(f, down.data(), down.size(), n) == TacticalMsgStatus::BadMagic);
}

void test_tactical_dedup_window(bs::test::SuiteContext& ctx) {
    TacticalDedup d(5000U);
    BS_TEST_CHECK(ctx, d.accept(42U, 1000U));
    BS_TEST_CHECK(ctx, !d.accept(42U, 1700U));  // répétition LoRa (~700 ms)
    BS_TEST_CHECK(ctx, !d.accept(42U, 5999U));
    BS_TEST_CHECK(ctx, d.accept(43U, 2000U));   // message suivant
    BS_TEST_CHECK(ctx, d.accept(42U, 6000U));   // fenêtre écoulée : nouveau message
    BS_TEST_CHECK(ctx, !d.accept(42U, 6500U));

    // Table pleine (8) : la plus ancienne entrée cède, aucune autre n'est oubliée.
    TacticalDedup full(5000U);
    for (uint8_t seq = 0U; seq < TacticalDedup::kSlots; ++seq) {
        BS_TEST_CHECK(ctx, full.accept(seq, 100U + seq));
    }
    BS_TEST_CHECK(ctx, full.accept(200U, 200U));  // remplace seq 0
    BS_TEST_CHECK(ctx, !full.accept(7U, 300U));
    BS_TEST_CHECK(ctx, !full.accept(1U, 300U));
    BS_TEST_CHECK(ctx, full.accept(0U, 300U));    // seq 0 n'est plus mémorisé

    // Passage de 0xFFFFFFFF ms sans incident.
    TacticalDedup wrap(5000U);
    BS_TEST_CHECK(ctx, wrap.accept(9U, 0xFFFFFF00UL));
    BS_TEST_CHECK(ctx, !wrap.accept(9U, 0x00000100UL));  // +512 ms
    BS_TEST_CHECK(ctx, wrap.accept(9U, 0x00001400UL));   // +5376 ms
}

void test_tactical_tx_queue_due_sent(bs::test::SuiteContext& ctx) {
    Wire a{};
    const size_t la = encode(makeDown("Re\xC3\xA7u", 0U, 9U), a); // « Reçu »
    TacticalTxQueue q(700U, 15000U);
    size_t len = 0U;
    BS_TEST_CHECK(ctx, q.dueSent() == 0U);
    BS_TEST_CHECK(ctx, q.push(a.data(), la, 0U));
    BS_TEST_CHECK(ctx, q.due(0U, len) != nullptr && q.dueSent() == 0U); // envoi initial
    q.markSent(0U);
    BS_TEST_CHECK(ctx, q.due(699U, len) == nullptr);
    BS_TEST_CHECK(ctx, q.due(700U, len) != nullptr && q.dueSent() == 1U); // répétition
    BS_TEST_CHECK(ctx, memcmp(q.due(700U, len), a.data(), la) == 0);       // même msg_seq
    q.markSent(700U);
    BS_TEST_CHECK(ctx, q.empty());
}

LoraTurnTaking::Config probeTurns() noexcept {
    LoraTurnTaking::Config c{};
    c.listen_after_tx_ms = 250U;
    c.rx_guard_max_ms = 900U;
    return c;
}

LoraTurnTaking::Config gatewayTurns() noexcept {
    LoraTurnTaking::Config c{};
    c.rx_guard_max_ms = 900U;
    c.sync_window_ms = 40U;
    c.sync_max_wait_ms = 2500U;
    return c;
}

void test_lora_turn_taking_probe(bs::test::SuiteContext& ctx) {
    LoraTurnTaking t(probeTurns());
    // Aucune émission passée : rien n'empêche la première.
    BS_TEST_CHECK(ctx, t.timingAllows(0U, false));
    BS_TEST_CHECK(ctx, t.channelAllows(false, 0U));
    t.noteTxStarted();
    // Après la fin d'émission : 250 ms d'écoute garantie.
    t.noteTxDone(1000U);
    BS_TEST_CHECK(ctx, !t.timingAllows(1000U, false));
    BS_TEST_CHECK(ctx, !t.timingAllows(1249U, false));
    BS_TEST_CHECK(ctx, t.timingAllows(1250U, false));
    // Une trame du QG arrive (en-tête valide) : émission reportée jusqu'à RX_DONE.
    BS_TEST_CHECK(ctx, !t.channelAllows(true, 1250U));
    BS_TEST_CHECK(ctx, !t.channelAllows(true, 1700U));
    BS_TEST_CHECK(ctx, t.channelAllows(false, 1710U));
    t.noteTxStarted();
    // Drapeau radio resté levé : report borné à 900 ms.
    t.noteTxDone(3000U);
    BS_TEST_CHECK(ctx, t.timingAllows(3300U, false));
    BS_TEST_CHECK(ctx, !t.channelAllows(true, 3300U));
    BS_TEST_CHECK(ctx, !t.channelAllows(true, 4199U));
    BS_TEST_CHECK(ctx, t.channelAllows(true, 4200U));
    // Sans synchronisation configurée, want_sync est sans effet.
    BS_TEST_CHECK(ctx, t.timingAllows(4300U, true));
}

void test_lora_turn_taking_gateway_sync(bs::test::SuiteContext& ctx) {
    LoraTurnTaking t(gatewayTurns());
    // Envoi initial : attend une trame de la Sonde (elle écoute juste après).
    BS_TEST_CHECK(ctx, !t.timingAllows(10000U, true));
    BS_TEST_CHECK(ctx, !t.timingAllows(11000U, true));
    t.notePeerHeard(11500U);
    BS_TEST_CHECK(ctx, t.timingAllows(11510U, true));
    BS_TEST_CHECK(ctx, t.timingAllows(11540U, true));
    BS_TEST_CHECK(ctx, !t.timingAllows(11541U, true)); // fenêtre de 40 ms dépassée
    t.noteTxStarted();
    t.noteTxDone(11990U); // sans fenêtre d'écoute côté Passerelle
    // Répétition (want_sync = faux) : seule une réception en cours la retarde.
    BS_TEST_CHECK(ctx, t.timingAllows(12210U, false));
    BS_TEST_CHECK(ctx, !t.channelAllows(true, 12210U));
    BS_TEST_CHECK(ctx, t.channelAllows(false, 12400U));
    t.noteTxStarted();
    // Sonde muette : l'envoi initial part quand même après 2,5 s d'attente.
    BS_TEST_CHECK(ctx, !t.timingAllows(20000U, true));
    BS_TEST_CHECK(ctx, !t.timingAllows(22499U, true));
    BS_TEST_CHECK(ctx, t.timingAllows(22500U, true));
    // idle() oublie l'attente : un nouveau message attend à nouveau la Sonde.
    t.idle();
    BS_TEST_CHECK(ctx, !t.timingAllows(30000U, true));
    t.notePeerHeard(30100U);
    BS_TEST_CHECK(ctx, t.timingAllows(30100U, true));
}

} // namespace

int run_tactical_msg_tests() noexcept {
    bs::test::SuiteContext ctx{};
    bs::test::runTestCase(ctx, "tactical_msg_round_trip_and_wire_layout",
                          test_tactical_msg_round_trip_and_wire_layout);
    bs::test::runTestCase(ctx, "tactical_msg_invalid_crc_rejected",
                          test_tactical_msg_invalid_crc_rejected);
    bs::test::runTestCase(ctx, "tactical_msg_invalid_fields_rejected",
                          test_tactical_msg_invalid_fields_rejected);
    bs::test::runTestCase(ctx, "tactical_text_truncated_on_utf8_boundary",
                          test_tactical_text_truncated_on_utf8_boundary);
    bs::test::runTestCase(ctx, "tactical_and_alert_frames_never_ambiguous",
                          test_tactical_and_alert_frames_never_ambiguous);
    bs::test::runTestCase(ctx, "tactical_relay_envelope", test_tactical_relay_envelope);
    bs::test::runTestCase(ctx, "tactical_command_parser", test_tactical_command_parser);
    bs::test::runTestCase(ctx, "tactical_tx_queue_repeat_capacity_ttl",
                          test_tactical_tx_queue_repeat_capacity_ttl);
    bs::test::runTestCase(ctx, "tactical_down_round_trip_and_golden",
                          test_tactical_down_round_trip_and_golden);
    bs::test::runTestCase(ctx, "tactical_down_invalid_crc_rejected",
                          test_tactical_down_invalid_crc_rejected);
    bs::test::runTestCase(ctx, "tactical_directions_and_alert_never_confused",
                          test_tactical_directions_and_alert_never_confused);
    bs::test::runTestCase(ctx, "tactical_dedup_window", test_tactical_dedup_window);
    bs::test::runTestCase(ctx, "tactical_tx_queue_due_sent", test_tactical_tx_queue_due_sent);
    bs::test::runTestCase(ctx, "lora_turn_taking_probe", test_lora_turn_taking_probe);
    bs::test::runTestCase(ctx, "lora_turn_taking_gateway_sync",
                          test_lora_turn_taking_gateway_sync);
    return ctx.failures;
}
