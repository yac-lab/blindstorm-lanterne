#include <Arduino.h>
#include <esp_random.h>
#include <string.h>

#include "config.h"
#include "core/alert_frame.h"
#include "core/ld2420_bootstrap.h"
#include "core/probe_engine.h"
#include "core/rf_scan_core.h"
#include "core/rf_scan_frame.h"
#include "core/tactical_msg.h"
#include "hal/hal_board.h"
#include "hal/hal_lora.h"
#if BS_DIAG_TEXT
#include "diag_text.h"
#endif

#if BS_NODE_ROLE == BS_ROLE_PROBE
#include "hal/hal_ble.h"
#include "hal/hal_imu.h"
#include "hal/hal_oled.h"
#include "hal/hal_piezo.h"
#include "hal/hal_radar.h"
#include "hal/hal_wifi_scan.h"
#endif

// Flux USB Serial : uniquement des Trames d'alerte binaires de 24 octets
// (aucun log texte, pour ne pas corrompre station/main.py --mode serial).
// Passerelle : s'y ajoutent les messages tactiques relayés (enveloppe 0xFE 0x52,
// voir core/tactical_msg.h) ; lit en entrée les lignes « MSG:<texte> » + LF de la
// Station et les émet en LoRa (trame FE 4E, jamais recopiée sur l'USB).
// Sonde : lit en entrée les lignes « MSG:<texte> » + LF du téléphone (trame FE 4D) et
// recopie en sortie les trames FE 4E valides reçues du QG.
// Les deux radios restent en réception continue hors émission (tour de parole LoRa).
// Exception : env `probe_diag` (-DBS_DIAG_TEXT=1) = lignes texte de diagnostic, sans binaire ;
// « DIAG:IMU=1 » + LF les remplace par une capture CSV de l'IMU à 100 Hz, « DIAG:IMU=0 »
// l'arrête (voir diag_text.h et station/tools/capture_imu.py) ; « DIAG:FAULT=… » + LF provoque
// une panne pour vérifier la reprise au banc.
// Balayage RF à la demande (voir core/rf_scan_frame.h) : la Sonde accepte aussi
// « SCAN_RF[:FAST|:FULL] » sur l'USB et la trame FE 50 du QG ; elle écrit le bilan FE 4F
// (16 o) sur l'USB et l'émet 2 fois en LoRa. La Passerelle traduit « SCAN_RF:FAST|FULL »
// de la Station en FE 50 (2 émissions) et relaie FE 4F à la Station sous l'enveloppe FE 53.
// Exception : env `probe_rawradar` (-DBS_RADAR_RAW_USB=1) = octets bruts du LD2420, sans
// Trame d'alerte (collecte terrain via station/tools/collect_field.py).

// Chien de garde matériel (enableLoopWDT() dans setup()) : setup() ou un tour de loop() bloqué
// 5 s redémarre la carte. Ces réglages viennent du SDK Arduino. Pires durées connues sur un
// composant muet : pile BLE 2 s, écran OLED 1 s, radio LoRa 0,3 s, IMU 0,2 s.
#if !CONFIG_ESP_TASK_WDT_INIT || !CONFIG_ESP_TASK_WDT_PANIC || CONFIG_ESP_TASK_WDT_TIMEOUT_S != 5
#error "Chien de garde : redémarrage après 5 s attendu (CONFIG_ESP_TASK_WDT_*)"
#endif

namespace {

bs::hal::LoraRadio g_lora;
#if BS_DIAG_TEXT
bs::diag::DiagText g_diag;
#elif BS_RADAR_RAW_USB
uint32_t g_raw_usb_dropped = 0U; // octets radar jetés (tampon USB plein ou hôte absent)
#else
uint32_t g_usb_skipped = 0U; // trames USB non écrites en entier (hôte lent ou absent)
#endif

void mirrorToUsb(const uint8_t* frame) {
#if BS_DIAG_TEXT
    (void)frame; // flux binaire coupé : la ligne texte occupe le port série
#elif BS_RADAR_RAW_USB
    (void)frame; // flux AlertFrame coupé : les octets bruts du LD2420 occupent le port série
#else
    constexpr size_t kLen = bs::core::kAlertFrameSize;
    if (Serial.availableForWrite() < static_cast<int>(kLen) || Serial.write(frame, kLen) < kLen) {
        ++g_usb_skipped;
    }
#endif
}

// ----------------------------------------------------------------------------
// Messagerie tactique, commune aux deux rôles : lignes « MSG:<texte> » reçues sur
// l'USB (téléphone côté Sonde, Station côté Passerelle), file LoRa de 2 places,
// chaque message émis 2 fois (même msg_seq) sans ACK radio.
// ----------------------------------------------------------------------------

constexpr uint8_t kProbeNodeId = 1U;

#if BS_NODE_ROLE == BS_ROLE_PROBE
constexpr uint8_t kMsgNodeId = kProbeNodeId;                      // FE 4D : Sonde émettrice
constexpr uint8_t kMsgMagic1 = bs::core::kTacticalMsgMagic1;
bs::core::TacticalTxQueue g_msg_tx(bs::hw::kTacticalRepeatMs, bs::hw::kTacticalTtlMs);
// Écoute garantie après chaque émission, puis report tant qu'une trame du QG arrive.
constexpr bs::core::LoraTurnTaking::Config kTurns{bs::hw::kLoraListenAfterTxMs,
                                                  bs::hw::kLoraRxGuardMaxMs, 0U, 0U};
#else
constexpr uint8_t kMsgNodeId = bs::core::kTacticalBroadcastNode;  // FE 4E : toutes les Sondes
constexpr uint8_t kMsgMagic1 = bs::core::kTacticalDownMagic1;
bs::core::TacticalTxQueue g_msg_tx(bs::hw::kTacticalDownRepeatMs, bs::hw::kTacticalTtlMs);
// Envoi initial juste après une trame de la Sonde (elle écoute alors), report pendant
// une réception en cours.
constexpr bs::core::LoraTurnTaking::Config kTurns{0U, bs::hw::kLoraRxGuardMaxMs,
                                                  bs::hw::kLoraDownSyncWindowMs,
                                                  bs::hw::kLoraDownSyncMaxWaitMs};
#endif

bs::core::TacticalCommandParser g_cmd;
bs::core::RfScanCommandParser g_scan_cmd; // « SCAN_RF… », alimenté avec les mêmes octets
bs::core::LoraTurnTaking g_turns(kTurns);
uint8_t g_msg_seq = 0U;

// Demande de balayage RF reçue sur l'USB (téléphone côté Sonde, Station côté Passerelle).
void onScanCommand(bs::core::RfScanMode mode, uint32_t now_ms);

#if BS_NODE_ROLE == BS_ROLE_PROBE
// Masquage logiciel des capteurs : lignes « MUTE:PIEZO|RADAR|IMU=0|1 » du téléphone.
void feedMuteCommand(uint8_t byte, uint32_t now_ms);
#endif

// Lecture USB bornée (kSerialCmdRxBudget octets par tour) : jamais d'attente.
void serviceCommands(uint32_t now_ms) {
    for (uint8_t budget = bs::hw::kSerialCmdRxBudget; budget > 0U; --budget) {
        if (Serial.available() <= 0) {
            return;
        }
        const int c = Serial.read();
        if (c < 0) {
            return;
        }
        if (g_scan_cmd.feed(static_cast<uint8_t>(c), now_ms)) {
            onScanCommand(g_scan_cmd.mode(), now_ms);
        }
#if BS_NODE_ROLE == BS_ROLE_PROBE
        feedMuteCommand(static_cast<uint8_t>(c), now_ms);
#endif
        if (!g_cmd.feed(static_cast<uint8_t>(c), now_ms)) {
            continue;
        }
        bs::core::TacticalMsgFrame msg{};
        msg.magic[1] = kMsgMagic1;
        msg.node_id = kMsgNodeId;
        msg.msg_seq = g_msg_seq++;
        msg.text_len = g_cmd.textLen();
        memcpy(msg.text.data(), g_cmd.text(), msg.text_len);
        uint8_t encoded[bs::core::kTacticalMsgMaxSize];
        size_t len = 0U;
        if (bs::core::encodeTacticalMsg(msg, encoded, sizeof(encoded), len) ==
            bs::core::TacticalMsgStatus::Ok) {
            (void)g_msg_tx.push(encoded, len, now_ms); // refus compté par la file
        }
    }
}

// Fin d'émission observée (TX_DONE, délai ou panne) : la radio est déjà repassée en
// écoute (LoraRadio en mode écoute au repos) ; départ de la fenêtre d'écoute.
void pollRadio(uint32_t now_ms) {
    const bool was_tx = g_lora.txBusy();
    g_lora.poll(now_ms);
    if (was_tx && !g_lora.txBusy()) {
        g_turns.noteTxDone(now_ms);
    }
}

// Tour de parole : timing pur d'abord, lecture radio (SPI) seulement ensuite.
bool mayTransmit(uint32_t now_ms, bool want_sync) {
    if (!g_lora.ready() || g_lora.txBusy()) {
        return false;
    }
    return g_turns.timingAllows(now_ms, want_sync) &&
           g_turns.channelAllows(g_lora.rxInProgress(), now_ms);
}

#if BS_NODE_ROLE == BS_ROLE_PROBE

bs::core::ProbeEngine g_engine(kProbeNodeId);
bs::core::Ld2420Bootstrap g_radar_boot;
bs::hal::RadarUart g_radar;
bs::hal::ImuMpu6050 g_imu;
bs::hal::PiezoAdc g_piezo;
bs::hal::BleScanner g_ble;

// File LoRa d'une seule place : la trame la plus récente remplace l'ancienne et
// expire après kLoraPendingTtlMs. Elle ne bloque jamais la production ni l'USB.
uint8_t g_pending[bs::core::kAlertFrameSize];
uint32_t g_pending_ms = 0U;
uint32_t g_lora_expired = 0U;
bool g_has_pending = false;
bs::core::LoraTxArbiter g_arbiter; // Trame en attente ou message : à qui la radio ?

// Sens retour : trames FE 4E du QG, dédupliquées (msg_seq, 5 s) puis recopiées
// telles quelles sur l'USB-OTG pour le téléphone.
bs::core::TacticalDedup g_down_dedup;
uint32_t g_down_ignored = 0U; // trames LoRa reçues mais non destinées au téléphone

// ----------------------------------------------------------------------------
// Masquage logiciel des capteurs (Vue Sonde USB-OTG) : lignes exactes
// « MUTE:PIEZO=1|0 », « MUTE:RADAR=1|0 », « MUTE:IMU=1|0 » + LF. Les capteurs restent
// alimentés et lus normalement (aucune broche flottante, aucune erreur I2C/UART) ;
// seule leur contribution au moteur de fusion est neutralisée. Tout est actif au
// démarrage ; aucun accusé n'est renvoyé, la Trame d'alerte reste inchangée.
// ----------------------------------------------------------------------------
bool g_mute_piezo = false;
bool g_mute_radar = false;
bool g_mute_imu = false;

// Ligne en cours (« MUTE:PIEZO=1 » = 12 o) : mêmes règles que TacticalCommandParser
// (CR ignoré, ligne trop longue ignorée, ligne incomplète abandonnée après
// kTacticalLineIdleMs). Toute ligne non reconnue est ignorée sans effet.
char g_mute_line[16];
uint32_t g_mute_last_byte_ms = 0U;
uint8_t g_mute_len = 0U;
bool g_mute_overflow = false;

#if BS_DIAG_TEXT
void provokeFault(bs::diag::FaultDrill drill) {
    switch (drill) {
        case bs::diag::FaultDrill::None:
            break;
        case bs::diag::FaultDrill::Radar: {
            // Redémarrage dont le bootstrap n'est pas prévenu : retour en mode texte d'usine.
            // Configuration ouverte d'abord : même s'il refusait de redémarrer, le radar se tait.
            constexpr uint8_t kVersion[2] = {bs::core::kLd2420ProtocolVersion, 0U};
            uint8_t cmd[2U * bs::core::kLd2420CmdMaxBytes];
            size_t n = bs::core::buildLd2420Command(bs::core::kLd2420CmdEnableConfig, kVersion,
                                                    sizeof(kVersion), cmd, sizeof(cmd));
            n += bs::core::buildLd2420Command(bs::core::kLd2420CmdRestart, nullptr, 0U, &cmd[n],
                                              sizeof(cmd) - n);
            (void)g_radar.write(cmd, n);
            break;
        }
        case bs::diag::FaultDrill::Imu:
            g_imu.sleepForDrill();
            break;
        case bs::diag::FaultDrill::Lora:
            g_lora.holdInResetForDrill();
            break;
        case bs::diag::FaultDrill::Loop: // jamais rendue : au chien de garde d'agir
            for (;;) {
                yield();
            }
    }
}
#endif

void applyMuteLine() {
    constexpr char kPrefix[] = "MUTE:";
    constexpr size_t kPrefixLen = sizeof(kPrefix) - 1U;
    const size_t len = g_mute_len;
    if (g_mute_overflow || len < (kPrefixLen + 3U) ||
        memcmp(g_mute_line, kPrefix, kPrefixLen) != 0) {
        return;
    }
    const char value = g_mute_line[len - 1U];
    if (g_mute_line[len - 2U] != '=' || (value != '0' && value != '1')) {
        return;
    }
    struct Target {
        const char* name;
        bool* flag;
    };
    const Target targets[] = {{"PIEZO", &g_mute_piezo}, {"RADAR", &g_mute_radar},
                              {"IMU", &g_mute_imu}};
    const size_t name_len = len - kPrefixLen - 2U;
    for (const Target& t : targets) {
        if (strlen(t.name) == name_len && memcmp(&g_mute_line[kPrefixLen], t.name, name_len) == 0) {
            *t.flag = (value == '1');
            return;
        }
    }
}

void feedMuteCommand(uint8_t byte, uint32_t now_ms) {
    if ((g_mute_len > 0U || g_mute_overflow) &&
        (now_ms - g_mute_last_byte_ms) > bs::hw::kTacticalLineIdleMs) {
        g_mute_len = 0U; // ligne interrompue (câble débranché, écriture partielle)
        g_mute_overflow = false;
    }
    g_mute_last_byte_ms = now_ms;
    if (byte == static_cast<uint8_t>('\n')) {
#if BS_DIAG_TEXT
        if (!g_mute_overflow) {
            provokeFault(g_diag.onCommand(g_mute_line, g_mute_len));
        }
#endif
        applyMuteLine();
        g_mute_len = 0U;
        g_mute_overflow = false;
        return;
    }
    if (byte == static_cast<uint8_t>('\r')) {
        return;
    }
    if (g_mute_len < sizeof(g_mute_line)) {
        g_mute_line[g_mute_len++] = static_cast<char>(byte);
    } else {
        g_mute_overflow = true; // « MSG:… » et autres lignes longues : jamais un MUTE
    }
}

// Radar masqué : les octets réels passent par un parseur local, et le moteur ne reçoit
// qu'une lecture « aucune présence » (distance inconnue) par lecture décodée. La cadence
// reste celle du LD2420 : flags 0x04 n'est levé que si le radar se tait réellement.
// Pendant l'init (Booting), le moteur garde le parseur réel (ACK attendus) : ses lectures
// ne votent pas et la dernière est aussitôt recouverte par une lecture calme.
bs::core::Ld2420Parser g_muted_radar_parser;
bool g_muted_radar_parsing = false;

bs::core::RadarReading calmRadarReading(uint32_t now_ms) {
    bs::core::RadarReading calm{};
    calm.timestamp_ms = now_ms;
    calm.state = bs::core::RadarTargetState::None;
    calm.has_distance = false; // presence_update reste vrai : vote « absent »
    return calm;
}

void feedRadar(const uint8_t* rx, size_t n, uint32_t now_ms) {
    if (!g_mute_radar) {
        g_muted_radar_parsing = false;
        (void)g_engine.feedRadarBytes(rx, n, now_ms);
        return;
    }
    if (g_radar_boot.link() == bs::core::RadarLink::Booting) {
        if (g_engine.feedRadarBytes(rx, n, now_ms) > 0U) {
            g_engine.feedRadarReading(calmRadarReading(now_ms), now_ms);
        }
        return;
    }
    if (!g_muted_radar_parsing) {
        g_muted_radar_parser.reset(now_ms); // aucun reste d'une trame d'avant le masquage
        g_muted_radar_parsing = true;
    }
    for (size_t i = 0U; i < n; ++i) {
        if (g_muted_radar_parser.feedByte(rx[i], now_ms)) {
            g_engine.feedRadarReading(calmRadarReading(now_ms), now_ms);
        }
    }
}

// IMU masquée : chaque échantillon réel est remplacé par le dernier relevé d'avant le
// masquage (variation nulle) ; la Sonde est vue immobile et posée au bout d'une seconde.
// Sans MPU-6050 (aucun échantillon), rien n'est inventé : l'IMU reste indisponible.
int16_t g_imu_hold_x = 0;
int16_t g_imu_hold_y = 0;
int16_t g_imu_hold_z = 0;
bs::hal::GyroRaw g_gyro_hold;
bool g_imu_hold_valid = false;

void feedImu(int16_t ax, int16_t ay, int16_t az, uint32_t now_ms) {
    if (!g_mute_imu || !g_imu_hold_valid) {
        g_imu_hold_x = ax;
        g_imu_hold_y = ay;
        g_imu_hold_z = az;
        g_gyro_hold = g_imu.gyro();
        g_imu_hold_valid = true;
    }
    g_engine.feedImuAccel(g_imu_hold_x, g_imu_hold_y, g_imu_hold_z, now_ms);
    g_engine.feedImuGyro(g_gyro_hold.x, g_gyro_hold.y, g_gyro_hold.z, now_ms);
}

// Seul un relevé vivant va au moteur ; un capteur perdu ou figé est signalé aussitôt.
void serviceImu(uint32_t now_ms) {
    int16_t ax = 0;
    int16_t ay = 0;
    int16_t az = 0;
    const bs::hal::ImuPoll result = g_imu.poll(now_ms, ax, ay, az);
    if (result == bs::hal::ImuPoll::Sample) {
        feedImu(ax, ay, az, now_ms);
    } else if (result == bs::hal::ImuPoll::Lost) {
        g_engine.notifyImuLost();
    }
#if BS_DIAG_TEXT
    if (result == bs::hal::ImuPoll::Sample || result == bs::hal::ImuPoll::Repeated) {
        g_diag.noteImu(now_ms, ax, ay, az, g_imu.gyro(), g_engine.imuState(now_ms));
    }
#endif
}

// Piézo masqué : crête nulle, donc aucun coup ni choc transmis. Son niveau réel passe
// toujours : l'état de l'ampli reste suivi.
void feedPiezo(uint16_t peak, uint16_t level, uint32_t now_ms) {
    g_engine.feedPiezoLevel(level);
    g_engine.feedPiezoPeak(g_mute_piezo ? 0U : peak, now_ms);
}

// ----------------------------------------------------------------------------
// Balayage RF passif à la demande : BLE dédié puis Wi-Fi promiscuous, jamais en même
// temps, LoRa en veille et radar / piézo / BLE périodique en pause pendant ~12-20 s.
// ----------------------------------------------------------------------------
bs::core::RfScanSession g_scan(kProbeNodeId);
bs::core::RfScanOutcome g_scan_outcome;
bs::core::TacticalDedup g_scan_dedup(bs::hw::kRfScanCmdDedupMs); // FE 50 répétée (cmd_seq)
// Bilan FE 4F : 2 émissions LoRa (même scan_seq), à tour de rôle avec les Trames d'alerte.
bs::core::TacticalTxQueue g_scan_tx(bs::hw::kRfScanResultRepeatMs, bs::hw::kTacticalTtlMs);
bs::hal::WifiPassiveScanner g_wifi;
bs::hal::ScanOled g_oled;
uint8_t g_scan_usb[bs::core::kRfScanFrameSize];
uint32_t g_scan_usb_ms = 0U;
uint32_t g_oled_close_ms = 0U;
uint32_t g_scan_refused = 0U; // demandes ignorées (balayage en cours ou délai de 10 s)
bool g_scan_usb_pending = false;
bool g_ble_dedicated = false;
bool g_oled_closing = false;

const char* scanModeText(bs::core::RfScanMode mode) {
    return (mode == bs::core::RfScanMode::Full) ? "COMPLET \xC2\xB7 11 CANAUX"
                                                : "RAPIDE \xC2\xB7 CH 1/6/11";
}

uint32_t scanEstimateMs(bs::core::RfScanMode mode) {
    return bs::core::rfScanBleWindowMs(mode) + bs::hw::kRfScanBleDrainMs +
           bs::core::rfScanWifiPlanMs(mode) + 500U; // init / arrêt du pilote Wi-Fi
}

uint8_t scanProgressPct(uint32_t now_ms) {
    const uint32_t pct = (g_scan.elapsedMs(now_ms) * 100U) / scanEstimateMs(g_scan.mode());
    return static_cast<uint8_t>((pct > 99U) ? 99U : pct);
}

void requestRfScan(bs::core::RfScanMode mode, bool from_qg, uint32_t now_ms) {
    if (g_scan.request(mode, from_qg, now_ms) != bs::core::RfScanRequestResult::Accepted) {
        ++g_scan_refused; // anti-rafale : aucun écho, le demandeur attend le bilan en cours
        return;
    }
    g_scan_outcome = bs::core::RfScanOutcome{};
    g_ble_dedicated = false;
    g_oled_closing = false;
    g_oled.open();
    g_oled.show("SCAN RF \xC2\xB7 RADIO", scanModeText(mode), "CAPTEURS EN VEILLE", 0U);
}

// Téléphone (USB-OTG) : « SCAN_RF », « SCAN_RF:FAST » ou « SCAN_RF:FULL ».
void onScanCommand(bs::core::RfScanMode mode, uint32_t now_ms) {
    requestRfScan(mode, false, now_ms);
}

// Bilan recopié sur l'USB-OTG en entier ou pas du tout ; réessayé si le tampon est plein.
void serviceScanUsb(uint32_t now_ms) {
#if BS_DIAG_TEXT || BS_RADAR_RAW_USB
    (void)now_ms;
    g_scan_usb_pending = false; // port série occupé par le diagnostic texte ou le radar brut
#else
    if (!g_scan_usb_pending) {
        return;
    }
    constexpr size_t kLen = bs::core::kRfScanFrameSize;
    if (Serial.availableForWrite() >= static_cast<int>(kLen)) {
        if (Serial.write(g_scan_usb, kLen) < kLen) {
            ++g_usb_skipped;
        }
        g_scan_usb_pending = false;
    } else if ((now_ms - g_scan_usb_ms) > bs::hw::kRfScanUsbRetryMs) {
        g_scan_usb_pending = false;
        ++g_usb_skipped;
    }
#endif
}

// OLED : laissé sur « ENVOI » le temps des deux émissions LoRa (5 s au plus), puis éteint.
void serviceOled(uint32_t now_ms) {
    if (!g_oled_closing) {
        return;
    }
    if (g_scan_tx.empty() || static_cast<int32_t>(now_ms - g_oled_close_ms) >= 0) {
        g_oled.close();
        g_oled_closing = false;
    }
}

void startWifiPhase(uint32_t now_ms) {
    g_scan.enterWifi();
    if (!g_wifi.start(g_scan.mode(), now_ms)) {
        g_scan_outcome.wifi_ok = false; // le bilan BLE est publié quand même
        g_scan.enterFinish();
    }
}

void stopWifiPhase(bool interrupted) {
    const bs::hal::WifiScanResult r = g_wifi.stop(interrupted);
    g_scan_outcome.wifi_ok = r.ok;
    g_scan_outcome.wifi = r.summary;
    g_scan_outcome.channels_scanned = r.channels_scanned;
    g_scan_outcome.partial = g_scan_outcome.partial || r.partial;
    g_scan.enterFinish();
}

void finishRfScan(uint32_t now_ms) {
    if (g_wifi.running()) {
        stopWifiPhase(true);
    }
    // Capteurs, BLE périodique et LoRa réactivés immédiatement.
    g_ble.resumePeriodic(now_ms);
    g_lora.resume();
    g_turns.noteTxDone(now_ms); // fenêtre d'écoute avant notre première émission
    const bs::core::RfScanFrame frame = g_scan.complete(g_scan_outcome, now_ms);
    g_scan_outcome = bs::core::RfScanOutcome{}; // aucune donnée de balayage conservée
    if (bs::core::encodeRfScanFrame(frame, g_scan_usb, sizeof(g_scan_usb)) ==
        bs::core::RfScanFrameStatus::Ok) {
        g_scan_usb_pending = true;
        g_scan_usb_ms = now_ms;
        serviceScanUsb(now_ms);
        (void)g_scan_tx.push(g_scan_usb, sizeof(g_scan_usb), now_ms);
    }
    char detail[24];
    (void)snprintf(detail, sizeof(detail), "BLE %u WIFI %u AP %u",
                   static_cast<unsigned>(frame.ble_count),
                   static_cast<unsigned>(frame.wifi_clients),
                   static_cast<unsigned>(frame.wifi_aps));
    g_oled.show("SCAN RF \xC2\xB7 ENVOI", detail, "CAPTEURS ACTIFS", 100U);
    g_oled_close_ms = now_ms + 5000U;
    g_oled_closing = true;
}

// Boucle de la Sonde pendant un balayage : IMU et Trames d'alerte (heartbeats) restent
// recopiées sur l'USB-OTG ; rien n'est confié à la LoRa (en veille) ; le radar est vidé
// sans être interprété (signal perdu au-delà de 3 s, signalé honnêtement par flags 0x04).
void rfScanLoop(uint32_t now_ms) {
    serviceCommands(now_ms); // « SCAN_RF » redondant ignoré ; « MSG: » mis en file
    uint8_t rx[64];
    (void)g_radar.read(rx, sizeof(rx)); // radar en veille : octets jetés
    serviceImu(now_ms);
    bs::core::AlertFrameV2 frame;
    uint8_t encoded[bs::core::kAlertFrameSize];
    if (g_engine.poll(now_ms, frame) &&
        bs::core::encodeAlertFrame(frame, encoded, sizeof(encoded)) == bs::core::AlertFrameStatus::Ok) {
        mirrorToUsb(encoded);
        g_engine.notifyTxStarted(now_ms); // cadence habituelle conservée sur l'USB
    }

    if (g_scan.overdue(now_ms) && (g_scan.phase() != bs::core::RfScanPhase::Finish)) {
        g_ble.abortDedicated(); // garde-fou : balayage interrompu, bilan partiel
        g_scan_outcome.partial = true;
        if (g_wifi.running()) {
            stopWifiPhase(true);
        }
        g_scan.enterFinish();
    }

    char title[24];
    switch (g_scan.phase()) {
        case bs::core::RfScanPhase::WaitRadioIdle: {
            pollRadio(now_ms); // laisse aboutir une émission en cours
            const bool ble_idle = g_ble.pausePeriodic(now_ms);
            if (!ble_idle && g_scan.elapsedMs(now_ms) < bs::hw::kRfScanRadioWaitMaxMs) {
                break;
            }
            if (!g_scan.radioReady(g_lora.txBusy(), now_ms)) {
                break;
            }
            g_lora.suspend(); // STDBY + PA coupé ; une émission résiduelle est abandonnée
            g_has_pending = false;
            g_turns.idle();
            g_ble_dedicated = g_ble.startDedicated(now_ms, bs::core::rfScanBleWindowMs(g_scan.mode()));
            g_oled.show("SCAN RF \xC2\xB7 BLE", scanModeText(g_scan.mode()), "CAPTEURS EN VEILLE",
                        scanProgressPct(now_ms));
            break;
        }
        case bs::core::RfScanPhase::Ble:
            if (!g_ble_dedicated) {
                startWifiPhase(now_ms); // pile BLE absente : BLE non OK, Wi-Fi quand même
                break;
            }
            if (g_ble.pollDedicated(now_ms, g_scan_outcome.ble)) {
                g_scan_outcome.ble_ok = true; // pile drainée : aucun chevauchement 2,4 GHz
                startWifiPhase(now_ms);
                break;
            }
            g_oled.show("SCAN RF \xC2\xB7 BLE", scanModeText(g_scan.mode()), "CAPTEURS EN VEILLE",
                        scanProgressPct(now_ms));
            break;
        case bs::core::RfScanPhase::Wifi:
            if (g_wifi.poll(now_ms)) {
                stopWifiPhase(false);
                break;
            }
            (void)snprintf(title, sizeof(title), "SCAN RF \xC2\xB7 WIFI %u/%u",
                           static_cast<unsigned>(g_wifi.channelRank()),
                           static_cast<unsigned>(g_wifi.planLength()));
            g_oled.show(title, scanModeText(g_scan.mode()), "CAPTEURS EN VEILLE",
                        scanProgressPct(now_ms));
            break;
        case bs::core::RfScanPhase::Finish:
            finishRfScan(now_ms);
            break;
        case bs::core::RfScanPhase::Idle:
            break;
    }
}

void mirrorDownlinkToUsb(const uint8_t* frame, size_t len) {
#if BS_DIAG_TEXT || BS_RADAR_RAW_USB
    (void)frame; // port série occupé par le diagnostic texte ou le radar brut
    (void)len;
#else
    if (Serial.availableForWrite() < static_cast<int>(len) || Serial.write(frame, len) < len) {
        ++g_usb_skipped;
    }
#endif
}

void serviceDownlink(uint32_t now_ms) {
    uint8_t buf[bs::hw::kLoraRadioMaxPayloadBytes];
    size_t len = 0U;
    int16_t rssi = 0;
    int8_t snr_qdb = 0;
    if (!g_lora.receive(buf, sizeof(buf), len, rssi, snr_qdb)) {
        return;
    }
    // Commande de balayage RF du QG (FE 50) : cible 0 ou cette Sonde, dédupliquée par
    // cmd_seq sur 5 s (la Passerelle l'émet 2 fois).
    bs::core::RfScanCmdFrame scan_cmd{};
    if (bs::core::decodeRfScanCmd(buf, len, scan_cmd) == bs::core::RfScanFrameStatus::Ok) {
        if (((scan_cmd.target_node_id == bs::core::kRfScanBroadcastNode) ||
             (scan_cmd.target_node_id == kProbeNodeId)) &&
            g_scan_dedup.accept(scan_cmd.cmd_seq, now_ms)) {
            requestRfScan(static_cast<bs::core::RfScanMode>(scan_cmd.mode), true, now_ms);
        } else {
            ++g_down_ignored;
        }
        return;
    }
    // Seules les trames FE 4E valides comptent : FE 4D et Trames d'alerte (d'une autre
    // Sonde) sont ignorées, sans aucun écho.
    bs::core::TacticalMsgFrame msg{};
    if ((bs::core::decodeTacticalMsg(buf, len, msg, bs::core::TacticalDirection::QgToProbe) !=
         bs::core::TacticalMsgStatus::Ok) ||
        ((msg.node_id != bs::core::kTacticalBroadcastNode) && (msg.node_id != kProbeNodeId)) ||
        !g_down_dedup.accept(msg.msg_seq, now_ms)) {
        ++g_down_ignored;
        return;
    }
    mirrorDownlinkToUsb(buf, len);
}

#if BS_RADAR_RAW_USB
// Recopie telle quelle d'un bloc lu sur Serial1, sans jamais bloquer : si le tampon
// USB n'a pas la place, le bloc entier est jeté et compté (le décodeur hôte se resynchronise).
void mirrorRadarRawToUsb(const uint8_t* data, size_t len) {
    if (Serial.availableForWrite() < static_cast<int>(len)) {
        g_raw_usb_dropped += static_cast<uint32_t>(len);
        return;
    }
    const size_t written = Serial.write(data, len);
    if (written < len) {
        g_raw_usb_dropped += static_cast<uint32_t>(len - written);
    }
}
#endif

void serviceLora(uint32_t now_ms) {
    if (g_has_pending && (now_ms - g_pending_ms) > bs::hw::kLoraPendingTtlMs) {
        g_has_pending = false; // radio en panne ou occupée trop longtemps
        ++g_lora_expired;
        g_turns.idle();
        return;
    }
    // Message tactique, puis bilan de balayage RF.
    size_t len = 0U;
    bs::core::TacticalTxQueue* queue = &g_msg_tx;
    const uint8_t* msg = g_msg_tx.due(now_ms, len);
    if (msg == nullptr) {
        queue = &g_scan_tx;
        msg = g_scan_tx.due(now_ms, len);
    }
    const bool msg_waiting = (msg != nullptr);
    switch (g_arbiter.next(g_has_pending, msg_waiting)) {
        case bs::core::LoraTxArbiter::Turn::Alert:
            if (mayTransmit(now_ms, false) && g_lora.send(g_pending, sizeof(g_pending), now_ms)) {
                g_has_pending = false;
                g_turns.noteTxStarted();
                g_arbiter.noteAlertSent(msg_waiting);
                g_engine.notifyTxStarted(now_ms); // cooldown mesuré depuis le départ TX réel
            }
            break;
        case bs::core::LoraTxArbiter::Turn::Message:
            if (mayTransmit(now_ms, false) && g_lora.send(msg, len, now_ms)) {
                queue->markSent(now_ms);
                g_turns.noteTxStarted();
                g_arbiter.noteMessageSent();
            }
            break;
        case bs::core::LoraTxArbiter::Turn::None:
            g_turns.idle();
            break;
    }
}

void probeLoop(uint32_t now_ms) {
#if BS_DIAG_TEXT
    g_diag.tick(now_ms, g_engine, g_piezo, g_lora, g_radar_boot);
#endif
    if (g_scan.active()) {
        rfScanLoop(now_ms);
        return;
    }
    serviceScanUsb(now_ms);
    serviceOled(now_ms);
    // LD2420 : init bornée (mode énergie 0x04), puis relance si ce mode est perdu ; rien ne
    // bloque. Radar masqué, ses trames ne passent plus par ce parseur : surveillance suspendue.
    if (!g_mute_radar || g_radar_boot.link() == bs::core::RadarLink::Booting) {
        uint8_t cmd[bs::core::kLd2420CmdMaxBytes];
        const size_t cmd_len = g_radar_boot.step(now_ms, g_engine.parser(), cmd, sizeof(cmd));
        if (cmd_len > 0U) {
            (void)g_radar.write(cmd, cmd_len);
        }
        g_engine.setRadarLink(g_radar_boot.link());
    }

    uint8_t rx[64];
    const size_t n = g_radar.read(rx, sizeof(rx));
    if (n > 0U) {
#if BS_RADAR_RAW_USB
        mirrorRadarRawToUsb(rx, n); // avant le parseur : octets strictement inchangés
#endif
        feedRadar(rx, n, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteRadarBytes(n);
#endif
    }

    serviceImu(now_ms);

    uint16_t peak = 0U;
    bool clipped = false;
    uint16_t level = 0U;
    if (g_piezo.poll(micros(), peak, clipped, level)) {
        feedPiezo(peak, level, now_ms);
#if BS_DIAG_TEXT
        g_diag.notePiezo(peak, clipped, level);
#endif
    }

    serviceCommands(now_ms);

    uint16_t ble = 0U;
    const bool ble_allowed =
        !g_lora.txBusy() && !g_has_pending && g_msg_tx.empty() && g_scan_tx.empty();
    if (g_ble.poll(now_ms, ble_allowed, ble)) {
        g_engine.feedBleCount(ble, now_ms);
#if BS_DIAG_TEXT
        g_diag.noteBle(ble);
#endif
    }

    pollRadio(now_ms);       // fin TX -> écoute continue aussitôt ; ré-init si panne
    serviceDownlink(now_ms); // message du QG (FE 4E) -> USB-OTG, avant toute émission

    // Production indépendante de l'état LoRa : le miroir USB n'est jamais figé.
    bs::core::AlertFrameV2 frame;
    uint8_t encoded[bs::core::kAlertFrameSize];
    if (g_engine.poll(now_ms, frame) &&
        bs::core::encodeAlertFrame(frame, encoded, sizeof(encoded)) == bs::core::AlertFrameStatus::Ok) {
        mirrorToUsb(encoded);
        // Après le miroir : le téléphone a déjà reçu le coup d'une Trame remplacée, pas le QG.
        g_arbiter.queueAlert(frame, g_has_pending);
        g_has_pending = bs::core::encodeAlertFrame(frame, g_pending, sizeof(g_pending)) ==
                        bs::core::AlertFrameStatus::Ok;
        g_pending_ms = now_ms;
    }
    serviceLora(now_ms);
}

#else // BS_ROLE_GATEWAY

uint32_t g_msg_usb_skipped = 0U; // messages relayés non écrits (hôte lent ou absent)
uint32_t g_scan_usb_skipped = 0U; // bilans RF relayés non écrits

// Commande de balayage RF (FE 50, toutes les Sondes) : 2 émissions à ~700 ms, même
// cmd_seq, envoi initial calé sur une trame de la Sonde comme les messages FE 4E.
bs::core::TacticalTxQueue g_scan_cmd_tx(bs::hw::kRfScanCmdRepeatMs, bs::hw::kTacticalTtlMs);
uint8_t g_scan_cmd_seq = 0U;

// Station : « SCAN_RF:FAST » ou « SCAN_RF:FULL » -> trame FE 50.
void onScanCommand(bs::core::RfScanMode mode, uint32_t now_ms) {
    bs::core::RfScanCmdFrame cmd{};
    cmd.target_node_id = bs::core::kRfScanBroadcastNode;
    cmd.cmd_seq = g_scan_cmd_seq++;
    cmd.mode = static_cast<uint8_t>(mode);
    uint8_t encoded[bs::core::kRfScanCmdFrameSize];
    if (bs::core::encodeRfScanCmd(cmd, encoded, sizeof(encoded)) == bs::core::RfScanFrameStatus::Ok) {
        (void)g_scan_cmd_tx.push(encoded, sizeof(encoded), now_ms); // refus compté par la file
    }
}

// Enveloppe USB d'un bilan RF (FE 53 + RSSI/SNR + 16 octets FE 4F), en entier ou pas du tout.
void relayRfScanToUsb(const uint8_t* frame, size_t len, int16_t rssi_dbm, int8_t snr_qdb) {
    uint8_t relay[bs::core::kRfScanRelaySize];
    const size_t n = bs::core::encodeRfScanRelay(frame, len, rssi_dbm, snr_qdb, relay, sizeof(relay));
    if (n == 0U || Serial.availableForWrite() < static_cast<int>(n) || Serial.write(relay, n) < n) {
        ++g_scan_usb_skipped;
    }
}

// Enveloppe USB d'un message tactique (RSSI/SNR de la Passerelle), écrite en entier ou pas du tout.
void relayTacticalToUsb(const uint8_t* frame, size_t len, int16_t rssi_dbm, int8_t snr_qdb) {
    uint8_t relay[bs::core::kTacticalRelayMaxSize];
    const size_t n = bs::core::encodeTacticalRelay(frame, len, rssi_dbm, snr_qdb, relay, sizeof(relay));
    if (n == 0U || Serial.availableForWrite() < static_cast<int>(n) || Serial.write(relay, n) < n) {
        ++g_msg_usb_skipped;
    }
}

void receiveUplink(uint32_t now_ms) {
    uint8_t buf[bs::hw::kLoraRadioMaxPayloadBytes];
    size_t len = 0U;
    int16_t rssi = 0;
    int8_t snr_qdb = 0;
    if (!g_lora.receive(buf, sizeof(buf), len, rssi, snr_qdb)) {
        return;
    }
    // Bilan de balayage RF (FE 4F, 16 o) reconnu avant toute autre trame ; une commande
    // FE 50 (d'une autre Passerelle) est ignorée.
    if (bs::core::isRfScanFrame(buf, len)) {
        relayRfScanToUsb(buf, len, rssi, snr_qdb);
        g_turns.notePeerHeard(now_ms); // la Sonde vient d'émettre : elle écoute
        return;
    }
    if (bs::core::isRfScanCmd(buf, len)) {
        return;
    }
    // Magic tactique testé avant le CRC : une Trame d'alerte garde son chemin historique.
    switch (bs::core::classifyLoraPayload(buf, len)) {
        case bs::core::LoraPayloadKind::AlertFrame:
            mirrorToUsb(buf);
            g_turns.notePeerHeard(now_ms); // la Sonde vient d'émettre : elle écoute
            break;
        case bs::core::LoraPayloadKind::TacticalMsg:
            relayTacticalToUsb(buf, len, rssi, snr_qdb);
            g_turns.notePeerHeard(now_ms);
            break;
        case bs::core::LoraPayloadKind::TacticalDown: // jamais relayée vers la Station
        case bs::core::LoraPayloadKind::Invalid:
            break;
    }
}

// Émission FE 4E : envoi initial calé juste après une trame de la Sonde (ou sans
// attendre si elle reste muette), répétition ~700 ms plus tard (même msg_seq),
// toujours reportée pendant une réception en cours.
void serviceDownlink(uint32_t now_ms) {
    size_t len = 0U;
    bs::core::TacticalTxQueue* queue = &g_msg_tx;
    const uint8_t* msg = g_msg_tx.due(now_ms, len);
    if (msg == nullptr) {
        queue = &g_scan_cmd_tx; // commande FE 50 après les messages FE 4E
        msg = g_scan_cmd_tx.due(now_ms, len);
    }
    if (msg == nullptr) {
        g_turns.idle();
        return;
    }
    const bool initial = (queue->dueSent() == 0U);
    // LoraRadio (écoute au repos) repasse en réception continue dès la fin du TX.
    if (mayTransmit(now_ms, initial) && g_lora.send(msg, len, now_ms)) {
        queue->markSent(now_ms);
        g_turns.noteTxStarted();
    }
}

void gatewayLoop(uint32_t now_ms) {
    pollRadio(now_ms);       // fin TX -> écoute continue aussitôt ; ré-init si panne
    serviceCommands(now_ms); // « MSG:<texte> » -> FE 4E ; « SCAN_RF:… » -> FE 50
    receiveUplink(now_ms);   // Trames d'alerte, FE 4D (FE 52) et FE 4F (FE 53) -> USB
    serviceDownlink(now_ms);
}

#endif

} // namespace

void setup() {
#if BS_DIAG_TEXT
    // Capture IMU (~4,4 ko/s) : ~230 ms de marge si le PC tarde à lire (256 octets : ~50 ms).
    Serial.setTxBufferSize(1024U);
#endif
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0U); // ne jamais bloquer si aucun hôte USB n'est connecté
    enableLoopWDT(); // setup() compris (0,5 s) : la pile BLE y attend son contrôleur sans limite
    bs::hal::boardInit();
    // Sonde et Passerelle : réception LoRa continue hors émission (messagerie
    // bidirectionnelle). En cas d'échec, LoraRadio coupe le PA et retente seule (poll).
    g_lora.setListenWhenIdle(true);
    (void)g_lora.begin();
    // msg_seq de départ aléatoire : après un redémarrage rapide, le destinataire (dédup
    // msg_seq sur 5 s : Station pour FE 4D, Sonde pour FE 4E) ne confond pas un nouveau
    // message avec l'ancien.
    g_msg_seq = static_cast<uint8_t>(esp_random() & 0xFFU);
#if BS_NODE_ROLE == BS_ROLE_PROBE
    // scan_seq de départ aléatoire : la Station déduplique (node_id, scan_seq) sur 5 s.
    g_scan = bs::core::RfScanSession(kProbeNodeId, static_cast<uint8_t>(esp_random() & 0xFFU));
#else
    g_scan_cmd_seq = static_cast<uint8_t>(esp_random() & 0xFFU);
#endif
#if BS_NODE_ROLE == BS_ROLE_PROBE
    (void)g_radar.begin();
    (void)g_imu.begin();
    (void)g_piezo.begin();
    (void)g_ble.begin();
    g_engine.reset(millis());
    g_radar_boot.start(millis());
    g_engine.setRadarLink(g_radar_boot.link());
#if BS_DIAG_TEXT
    g_diag.begin(millis());
#endif
#endif
}

void loop() {
#if BS_NODE_ROLE == BS_ROLE_PROBE
    probeLoop(millis());
#else
    gatewayLoop(millis());
#endif
}
