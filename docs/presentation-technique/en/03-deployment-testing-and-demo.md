# 03 — Deployment, Testing, and Demonstration

[Index](README.md)

Run the commands below in PowerShell from the repository root unless otherwise indicated. The example COM port numbers depend on how Windows assigns USB ports.

## Toolchain and setup

| Area | Prerequisites |
| --- | --- |
| Firmware | A C++17-capable `g++` for host tests. PlatformIO with Arduino and the `heltec_wifi_lora_32_V4` target for ESP32-S3 builds. The configuration pins `platformio/espressif32 @ 8.0.0` and declares RadioLib and U8g2. |
| Station | Python with the two dependencies pinned in `station/requirements.txt` (pySerial and websockets). Station replay uses the supplied CSV files. The training and stress tools in `station/tools/` also need `station/requirements-ml.txt` (scikit-learn and NumPy); without it, their tests are skipped. |
| Console | Flutter SDK with Dart compatible with `^3.9.0`. The Web Console runs in a browser. Building and auditing the APK requires the Android SDK and its build tools. |
| Hardware operation | A Probe and Gateway for the LoRa link. An available serial port for the Station. An Android phone that supports USB-OTG for the direct field link. |

Install the software dependencies from the repository manifests. The verification and launch scripts prefer the interpreter in `station\.venv` when it exists.

```powershell
python -m venv .\station\.venv
& .\station\.venv\Scripts\python.exe -m pip install -r .\station\requirements.txt

Push-Location .\app
flutter pub get
Pop-Location
```

[platformio.ini](../../../platformio.ini) · [station/requirements.txt](../../../station/requirements.txt) · [app/pubspec.yaml](../../../app/pubspec.yaml) · [scripts/verify.ps1](../../../scripts/verify.ps1).

## Build and verification

```powershell
.\scripts\verify.ps1 -Scope all
```

The script runs the checks below and stops at the first failure.

| Scoped command | Checks performed |
| --- | --- |
| `.\scripts\verify.ps1 -Scope firmware` | Builds and runs the native suites with `BS_NODE_ROLE=1` and `BS_NODE_ROLE=2`, then runs `pio run -e probe_diag -e probe -e gateway`. |
| `.\scripts\verify.ps1 -Scope station` | Runs `python -m unittest discover -s station -p "test_*.py"` with the selected interpreter, then `python -X utf8 -m unittest discover -s station/tools -p "test_*.py"`, because the first discovery run does not recurse into that folder. |
| `.\scripts\verify.ps1 -Scope app -BuildWeb` | Runs `flutter analyze`, checks Web and Android import isolation, and runs the Flutter VM tests. It then runs `flutter build web --release --no-web-resources-cdn`, checks for CDN references covered by the audit, and verifies that CanvasKit is bundled locally. `-Scope all` includes this build. |
| `.\scripts\verify.ps1 -Scope app -BuildApk` | Adds `flutter build apk --release --target-platform android-arm`. The `aapt` audit checks the `armeabi-v7a` ABI, the absence of internet permission, and four MP3 files stored without compression. |

To rerun only the Station tools tests, use the dedicated discovery command from the repository root.

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 -m unittest discover -s station/tools -p 'test_*.py'
```

The native suites exercise the fusion engine, codecs, radio queues, and RF observation processing with test inputs. The Station suite covers WebSocket replay, serial multiplexing, deduplication, and the journal. The Dart suite checks protocol contracts, source transitions, commands, and interface states. The script excludes tests annotated with `@TestOn('browser')` from the VM run. The assembled hardware and radio link require a separate check. [Verification script](../../../scripts/verify.ps1) · [Native tests](../../../test/native/) · [Station tests](../../../station/test_station.py) · [Dart tests](../../../app/test/).

## Running with hardware

After loading the `probe` and `gateway` firmware onto their respective boards, the Station opens the Gateway’s USB serial port. The launcher example uses `COM5` at 115,200 baud. A local HTTP server serves the Web build on port 8080.

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb
.\scripts\preflight_jury.ps1
.\scripts\start_demo.ps1 -Port COM5 -Baud 115200 -HttpPort 8080
```

The preflight script inspects the Web build and TCP ports 8080 and 8765. It also checks `COM5` and the Android environment through ADB when those checks are available. `-SkipHardware` limits preflight to the Web build and TCP ports. Exit codes are 0 for success, 1 for failure, and 2 if warnings are present.

The launcher requires an existing Web build and tests whether the serial port and HTTP port are available. It starts the Station in `serial` mode and serves the site at `http://127.0.0.1:8080`. From that address, the console automatically attempts a connection to `ws://127.0.0.1:8765`. Pressing `Ctrl+C` stops both processes. To run only the Station, use the command below to expose the same WebSocket data. By default, the serial journal is written to `data/sessions/`. Use `--no-journal` to keep analysis enabled without writing a journal.

```powershell
& .\station\.venv\Scripts\python.exe .\station\main.py --mode serial --port COM5 --baud 115200
```

With the APK, the phone connects directly to the Probe over USB-OTG ([installation and trials (French)](../../../app/android/ESSAI_APK.md)). To check the Probe from the PC, follow the [guided diagnostic (French)](../../hw/diagnostic-sonde.md) using the `probe` profile and the Probe’s assigned serial port (`COM7` on the bench). [Local launcher](../../../scripts/start_demo.ps1) · [Preflight script](../../../scripts/preflight_jury.ps1) · [Station arguments](../../../station/main.py) · [Assembly document](../../hw/assemblage.md).

## Demonstration without hardware

For standalone mode, serve the static Web build and select **Lancer la démonstration** (Start the demo), even if the local console is trying to connect to the Station. The console reads the three scenarios and voice alerts from bundled assets.

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb
& .\station\.venv\Scripts\python.exe -m http.server 8080 --bind 127.0.0.1 --directory app/build/web
```

To exercise the WebSocket path in simulation, also run the Station in `replay` mode in a second terminal. It reads the bench CSV recordings and publishes them with their recorded confidence values. The browser at `http://127.0.0.1:8080` can then use the local Station.

```powershell
& .\station\.venv\Scripts\python.exe .\station\main.py --mode replay --scenario auto
```

[app/lib/feed.dart](../../../app/lib/feed.dart) · [Bundled recording](../../../app/assets/radar_replay.json) · [station/main.py](../../../station/main.py) · [CSV recordings](../../../data/radar_bench/).

## Cloudflare Pages and offline operation

The directory that can be published to Cloudflare Pages is the static `app/build/web` output. It contains the Flutter Web application and its assets. The firmware runs on the boards, and the Python Station runs on the PC. In the field, the same bundle can be served at `127.0.0.1` and connected to the Station’s WebSocket on that machine.

The `--no-web-resources-cdn` flag and the bootstrap file configure relative URLs for CanvasKit and fallback fonts. The app bundles NotoSans, the recordings, and all four MP3s. Opening a hosted URL for the first time requires a connection to the hosting service. To start offline on a new machine, serve a local copy of the build. The Station operates offline with its local clips and calls no remote service.

| Release target | Role and supporting evidence |
| --- | --- |
| `main` | Reference branch for operation with hardware, the Station, and the standalone Demo. |
| Public preview | Hosted standalone Demo, linked from the [project README](../../../README.md). |

The repository scripts build, verify, and serve the artifact locally. The repository does not record the commit, settings, or command used to publish the preview. [Build script](../../../scripts/verify.ps1) · [Flutter Web bootstrap](../../../app/web/flutter_bootstrap.js) · [Bundled assets](../../../app/pubspec.yaml) · [Data source selection](../../../app/lib/feed.dart) · [Station voice service](../../../station/voice_service.py).
