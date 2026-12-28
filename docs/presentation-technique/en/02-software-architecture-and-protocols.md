# 02 — Software Architecture and Protocols

[Index](README.md)

## Software layers

| Layer | Responsibilities | Entry points |
| --- | --- | --- |
| C++17 firmware | Two roles compiled from the same program. The `hal/` layer drives peripherals. `core/` contains the codecs, fusion engine, and classifier and uses neither Arduino dependencies nor dynamic allocation. The main loop coordinates acquisition, USB commands, and the radio. | [platformio.ini](../../../platformio.ini) · [src/main.cpp](../../../src/main.cpp) · [src/hal/](../../../src/hal/) · [src/core/](../../../src/core/) |
| Python Station | In serial mode, asynchronously reads from the Gateway, decodes frames, publishes WebSocket events, and analyzes each Probe over time. The JSONL journal records frames, assessments, messages, and RF scan reports. In replay mode, the Station plays back the bench radar captures without running a model. | [station/main.py](../../../station/main.py) · [station/analysis.py](../../../station/analysis.py) · [station/captures.py](../../../station/captures.py) |
| Flutter console | Shares a user interface across platforms. `BlindStormFeed` manages three input sources and switches between them. The browser offers the Station and Demo mode. The Android APK offers USB-OTG and Demo mode. | [app/lib/main.dart](../../../app/lib/main.dart) · [app/lib/feed.dart](../../../app/lib/feed.dart) · [app/lib/platform/probe_link.dart](../../../app/lib/platform/probe_link.dart) |

The firmware initializes the LD2420 in energy mode and restarts it if energy frames stop for 2 s. When energy readings are available, the `probe` profile uses a decision tree with integer thresholds on distance and radar gate energies. Otherwise, the fusion engine can use the decoded presence state, but never goes beyond the suspect state. Three matching radar observations confirm a class, and five observations of absence return the engine to idle. If the sum of absolute changes across the three axes exceeds 80 mg between two samples and no knock explains it, the engine invalidates its current radar decisions and requires 500 ms of steady readings before returning to the stable state. With the IMU unavailable, the engine falls back to degraded radar operation and ignores the piezo. A frozen IMU counts as unavailable, and the firmware restarts it.

For structural listening, two knocks at most 3 s apart, or one knock corroborating a suspect radar reading in energy mode, can confirm an alert. A knock is accepted 1.2 s after impact if the Probe is still at rest, even if it is clipped. A rebound, meaning less than half the previous knock’s peak within 500 ms, does not count. The gyroscope tells a resting Probe from a handheld one: beyond 1° of rotation, knocks are ignored until the Probe has been steady for 1 s. The piezo is also ignored when its amplifier loses power. Passive BLE detection adds context to telemetry. Scores describe the embedded decisions. [Radar initialization](../../../src/core/ld2420_bootstrap.cpp) · [Fusion engine](../../../src/core/probe_engine.cpp) · [Engine thresholds](../../../src/core/probe_engine.h) · [Handheld detection](../../../src/core/hand_detector.h) · [Classifier](../../../src/core/tinyml_classifier.cpp).

The nominal acquisition rates are 100 Hz for the IMU and 8 kHz for the piezo. The firmware summarizes the piezo signal in windows of 256 samples, or 32 ms at the nominal rate. It reads the radar UART stream at 115,200 baud. These rates are independent of the Alert Frame generation interval. [Hardware configuration](../../../src/config.h) · [Piezo sampling](../../../src/hal/hal_piezo.cpp).

## Normal data path and return path

```mermaid
sequenceDiagram
    participant A as Android Console
    participant S as Probe
    participant P as Gateway
    participant T as Station
    participant W as Web Console
    S-->>A: USB-OTG · AlertFrameV2
    S->>P: LoRa · AlertFrameV2
    P->>T: USB serial · same 24 bytes
    T-->>W: WebSocket · telemetry, then alert on each new episode
    A->>S: USB-OTG · MSG command line
    S->>P: LoRa · FE 4D
    P->>T: USB serial · FE 52
    T-->>W: WebSocket · operator_message
    W->>T: WebSocket · send_operator_message
    T->>P: USB serial · MSG command line
    P->>S: LoRa · FE 4E
    S-->>A: USB-OTG · FE 4E
```

## v2 Alert Frame and serial multiplexing

An Alert Frame is exactly **24 bytes**. Multibyte integers are little-endian. Each LoRa packet carries one frame. On serial links, frames are sent back to back without delimiters. The first byte, `02`, is the version, followed by the type. CRC-16/CCITT-FALSE (polynomial `0x1021`, initial value `0xFFFF`) covers bytes 0 through 21. The [shared contract](../../../contract/protocol.json) is the reference for these bytes, the USB command lines, and the JSON messages: the firmware, Station, and app tests are checked against it.

| Offset | Size | Field and meaning |
| --- | ---: | --- |
| 0 | 1 | `version` is 2. |
| 1 | 1 | `type` is 1 for an alert and 2 for a heartbeat. |
| 2 | 2 | `seq` is the 16-bit frame counter. |
| 4 | 4 | `uptime_ms` is the time since boot in milliseconds. |
| 8 | 2 | `dist_cm` is the distance in centimeters. The Station and Flutter convert `0xFFFF` to `null`. |
| 10 | 2 | `piezo_shock` is the peak piezo value in ADC counts since the previous frame. |
| 12 | 1 | `tinyml_class` ranges from 0 to 4, mapped to `absent`, `dynamic`, `static`, `structural_knock`, and `unknown`. |
| 13 | 1 | `tinyml_state` ranges from 0 to 2, mapped to `idle`, `suspect`, and `confirmed`. |
| 14 | 1 | `confidence_pct` ranges from 0 to 100. |
| 15 | 1 | `flags` marks a stable IMU (`0x01`), BLE devices (`0x02`), missing radar signal (`0x04`), and a piezo shock (`0x08`). |
| 16 | 1 | `radar_state` encodes absence (0), movement (1), a static target (2), or presence without motion classification (3). |
| 17 | 1 | `ble_count` counts devices observed during periodic BLE listening. |
| 18 | 1 | `node_id` identifies the Probe. The `probe` firmware sets it to 1. |
| 19–21 | 3 | Reserved bytes, transmitted as zeros. |
| 22–23 | 2 | CRC-16/CCITT-FALSE. |

The engine targets one heartbeat every **2 s** while idle and one Alert Frame every **500 ms** in the suspect or confirmed states. The first confirmation of a class can trigger an immediate transmission. Radio delays, interleaved messages, and USB congestion can lengthen the observed intervals. USB frame generation continues if LoRa becomes unavailable. The port is configured for **115,200 baud**, with **8N1** on Android. Commands from the host are text lines terminated by LF. The `probe_diag` and `probe_rawradar` profiles replace the USB Alert Frame output with text diagnostics or the raw radar stream, respectively.

| Prefix | Size on the wire | Path and purpose |
| --- | ---: | --- |
| `02` | 24 bytes | `AlertFrameV2` over LoRa and on both serial outputs. |
| `FE 4D` | 8–55 bytes | Tactical message from Probe to Gateway over LoRa. |
| `FE 4E` | 8–55 bytes | Tactical message from Gateway to Probe over LoRa, then from Probe to Android over USB-OTG. |
| `FE 4F` | 16 bytes | RF scan report from Probe to Gateway over LoRa and to Android over USB-OTG. |
| `FE 50` | 7 bytes | Former RF scan request from Gateway to Probe over LoRa. The Station and app no longer send it. |
| `FE 52` | 13–60 bytes | Gateway relay of an `FE 4D` message to the Station over USB serial. |
| `FE 53` | 21 bytes | Gateway relay of an `FE 4F` report to the Station over USB serial. |

The `FE 52` and `FE 53` wrappers add five bytes to the full radio frame. They contain a two-byte prefix, a little-endian `int16` LoRa RSSI, and a signed SNR in quarter-decibel units. The Station and APK buffer stream fragments, recognize the prefix and size, validate the enclosed frame, and resynchronize after invalid bytes. [C++ codec](../../../src/core/alert_frame.cpp) · [Python codec](../../../station/alert_frame.py) · [Gateway serial stream](../../../station/tactical_msg.py) · [Dart codec](../../../app/lib/alert_frame.dart) · [Flutter data sources](../../../app/lib/feed.dart) · [Timing and build profiles](../../../src/config.h).

## LoRa and tactical messaging

Both roles use **915 MHz**, **SF10**, **125 kHz** bandwidth, a **4/5** coding rate, sync word **`0x12`**, an eight-symbol preamble, and a configured transmit power of **14 dBm**. The SX1262 CRC is in addition to the application frame CRC. The radio is half-duplex and listens while idle. The Probe reserves 250 ms for listening after a transmission. The Gateway attempts to send the first copy just after a Probe frame, with a bounded wait.

The host writes `MSG:<text>` followed by LF. In an `FE 4D` or `FE 4E` frame, the fixed two-byte prefix is followed by one byte each for `node_id`, `msg_seq`, and `text_len`, then by the text and a two-byte CRC. The text takes **1 to 48 UTF-8 bytes**. The encoder sanitizes control characters and truncates only at character boundaries. On the return path, `node_id = 0` addresses all Probes. Each tactical queue holds up to two messages. The sender attempts two transmissions with the same sequence number, with a nominal retry delay of 400 ms on the Probe or 700 ms on the Gateway. Queued messages expire after 15 s. Receivers suppress duplicates within 5 s.

A successful serial write confirms that the command reached the USB interface. The radio protocol provides no delivery acknowledgment. While idle, the Probe sends an Alert Frame before a message. During a continuous alert, it alternates them: a message goes out right after an Alert Frame, then another Alert Frame goes out before the next message. A new alert or a knock goes ahead of the message, for at most three Alert Frames in a row. On the phone, a message from HQ appears as a banner, with a vibration. The CRC checks data integrity. The protocol provides neither authentication nor payload encryption. [LoRa driver](../../../src/hal/hal_lora.cpp) · [Tactical frame contract and queues](../../../src/core/tactical_msg.h) · [Tactical codec](../../../src/core/tactical_msg.cpp) · [Flutter validation](../../../app/lib/operator_message.dart).

## Software sensor masking

The APK’s Probe View sends `MUTE:PIEZO=1`, `MUTE:RADAR=1`, or `MUTE:IMU=1` on a line terminated by LF. A value of `0` restores the sensor’s contribution. The sensors remain powered and sampled. The firmware changes the data passed to the fusion engine.

- **Piezo.** New windows are reported with a zero peak. Their actual mean level is still tracked to monitor the amplifier’s power supply.
- **Radar.** Each decoded observation becomes an absence observation with unknown distance. The observation timing is preserved. Flag `0x04` still indicates that no usable radar signal is available.
- **IMU.** Each received reading is replaced by the last retained one, acceleration and rotation, or by the first reading if no reference is available. The engine then sees a motionless Probe, treated as at rest after one second. With no readings, the IMU stays unavailable.

All three inputs contribute at startup. The console updates its switches after writing to USB. On reopening the port, it attempts to restore all three inputs if masking may still be active. The firmware sends no acknowledgment. [Fusion integration](../../../src/main.cpp) · [Dart command](../../../app/lib/sensor_mute.dart) · [Console state tracking](../../../app/lib/feed.dart).

## Passive RF detection

During normal operation, the Probe can listen for BLE advertisements for up to 1.5 s, with intervals of approximately 10 s when radio activity and queues permit. The engine receives the larger of the two most recent counts. The dedicated Wi-Fi scan runs on demand: the phone sends `SCAN_RF:FAST` or `SCAN_RF:FULL` followed by LF. HQ receives the report but cannot start the scan.

The Probe waits for any active transmission to finish, up to a fixed limit, then suspends LoRa. The dedicated passive BLE scan (3.5 s in fast mode and 4 s in full mode) runs before listening on 2.4 GHz Wi-Fi. The fast scan covers channels 1, 6, and 11. The full scan covers channels 1 through 11. The firmware examines BLE advertisements and relevant received 802.11 headers without associating with a Wi-Fi network. Counts include signals of −85 dBm or stronger, with a subtotal for BLE devices and Wi-Fi clients at −68 dBm or stronger. The dedicated scan deduplicates observations using hashes held in RAM and clears them at the end. The report combines BLE device, Wi-Fi client, and access point counts, peak RSSI values, duration, and scan phase status. It carries neither addresses nor SSIDs.

After the `FE 4F` prefix, the report contains the Probe identifier, scan sequence number, phase and origin flags, duration, counts and RSSI values, the number of access points and channels scanned, and the CRC. An observation RSSI of −127 becomes `null` in the JSON report. [Binary format](../../../src/core/rf_scan_frame.h) · [JSON mapping](../../../station/rf_scan.py).

During the scan (12 to 20 s), the Probe does not listen on LoRa. A message sent by HQ at that time is lost, and HQ gets no warning. The phone blocks its own messages until the report arrives. The Probe continues to poll the IMU and produce Alert Frames over USB. It drains the radar stream without interpreting it and withholds piezo windows from the fusion engine. The radar can enter the missing-signal state after 3 s. When the scan ends, the Probe resumes its main loop, writes the `FE 4F` report over USB, and schedules two LoRa transmissions. The Gateway relays the report as `FE 53`. At the 30 s limit, the firmware stops the scan and reports partial results. It waits 10 s from the end of one scan before accepting another request. [Scan sequencing](../../../src/main.cpp) · [RF scan plans and aggregation](../../../src/core/rf_scan_core.cpp) · [BLE](../../../src/hal/hal_ble.cpp) · [Wi-Fi](../../../src/hal/hal_wifi_scan.cpp) · [RF frames](../../../src/core/rf_scan_frame.h) · [Python decoder](../../../station/rf_scan.py).

## Local WebSocket and JSON messages

The Station listens on `ws://127.0.0.1:8765` by default. It rejects pages that are not served by the same PC (`localhost`, `127.0.0.1`, or `[::1]`). A local tool that sends no `Origin` header is still accepted. The Station publishes JSON text messages of the form `{"version":1,"type":"…","mode":"serial","timestamp_ms":0,"data":{}}`. The mode is `serial` or `replay`. The envelope timestamp is in milliseconds since the Unix epoch. The Probe supplies `uptime_ms` separately.

| Station → console | Contents |
| --- | --- |
| `status` | Current scenario or `null`. In serial mode, also includes `serial_connected`, and `journal_error` if the session journal has stopped. |
| `telemetry` | Classification, state, score, and distance. Serial mode exposes fields including `seq`, `node_id`, `flags`, `piezo_shock`, and `ble_count`. Replay mode supplies radar gate readings and the capture timestamp. Unavailable fields are `null`. |
| `alert`, `voice` | A reading with `alert_id`, followed by the announcement linked to that ID. In serial mode, each episode (knock or presence) produces a single alert and a single announcement, and closes after 6 s without a confirmed Alert Frame. Announcements are at least 4 s apart, except for knocks. The announcement includes text, the `ht` language code, source, MIME type, and base64 audio when available. |
| `assessment` | Per-Probe serial analysis, including estimates of lost or duplicate frames, distance trend, and knock timing. None while the Gateway is disconnected. |
| `operator_message` | Direction, Probe identifier or broadcast target, text, sequence number, and radio metrics when available. |
| `rf_scan_result` | Aggregate report of a scan, with origin, duration, channels, counts, and radio metrics. A second copy received within 20 s is ignored. |
| `error` | Error code and reason when available, including serial disconnects (`serial_lost`, sent once per disconnect) and rejected commands. |

The console sends two commands as flat objects: `{"type":"set_scenario","scenario":"auto"}` for Station replay and `{"type":"send_operator_message","text":"…"}` for serial mode. On connection, the Station sends the status, then up to 30 alerts, 20 messages, and 10 RF scan reports, followed by the last announcement, telemetry up to 6 s old, and, if the Gateway is connected, available assessments. The Station rejects a `send_operator_message` received less than 3 s after the previous one. Flutter retries the connection at 3 s intervals after losing the Station. [Station](../../../station/main.py) · [Analysis](../../../station/analysis.py) · [Flutter consumer](../../../app/lib/feed.dart).

## Standalone Demo mode and Haitian Creole voice alerts

Standalone replay reads `app/assets/radar_replay.json` and follows the recording’s time intervals. It offers three scenarios (absence, stationary presence, and moving presence) and an automatic cycle. It runs without hardware or a Python process. It starts only on a user action (**Lancer la démonstration**, Start the demo), never on launch or after a WebSocket disconnect. When the console is hosted on a non-local address, it opens on “Aucune source” (No source) without automatically trying to connect to the Station. The Station’s `replay` mode is a separate execution path. It replays the radar bench CSVs with recorded confidence values, averaged over 3 s, and confirms a presence after 3 s.

The app includes four Haitian Creole clips for `dynamic`, `static`, `structural_knock`, and `unknown`. In the browser, a user gesture unlocks the audio player. Android uses `MediaPlayer` to play the clips. For announcements delivered over WebSocket, the Station reads its local MP3s. If a clip is missing, it sends the text alone. [Bundled recording](../../../app/assets/radar_replay.json) · [Flutter assets](../../../app/pubspec.yaml) · [Web player](../../../app/lib/platform/voice_player_web.dart) · [Android player](../../../app/lib/platform/voice_player_native.dart) · [Station voice service](../../../station/voice_service.py).
