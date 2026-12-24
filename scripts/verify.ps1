param(
    [ValidateSet("all", "firmware", "station", "app")]
    [string]$Scope = "all",
    [switch]$BuildWeb,
    [switch]$BuildApk
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$Python = Join-Path $RepoRoot "station\.venv\Scripts\python.exe"
if (-not (Test-Path $Python)) { $Python = "python" }

function Run-Step($Name, [scriptblock]$Action) {
    Write-Host "`n=== $Name ===" -ForegroundColor Cyan
    & $Action
    if ($LASTEXITCODE -ne 0) {
        Write-Error "ECHEC : $Name (code $LASTEXITCODE)"
        exit $LASTEXITCODE
    }
}

Push-Location $RepoRoot
try {
    if ($Scope -in @("all", "firmware")) {
        New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "build") | Out-Null

        Run-Step "Tests natifs C++17 — Probe" {
            $core = Get-ChildItem "src/core/*.cpp" | ForEach-Object FullName
            $tests = Get-ChildItem "test/native/*.cpp" | ForEach-Object FullName
            & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=1 -Isrc @core @tests -o build/test_probe.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & .\build\test_probe.exe
        }

        Run-Step "Tests natifs C++17 — Gateway" {
            $core = Get-ChildItem "src/core/*.cpp" | ForEach-Object FullName
            $tests = Get-ChildItem "test/native/*.cpp" | ForEach-Object FullName
            & g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=2 -Isrc @core @tests -o build/test_gw.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & .\build\test_gw.exe
        }

        Run-Step "Firmware PlatformIO (probe_diag, probe, gateway)" {
            pio run -e probe_diag -e probe -e gateway
        }
    }

    if ($Scope -in @("all", "station")) {
        Run-Step "Tests Python (station)" {
            & $Python -m unittest discover -s station -p "test_*.py"
        }

        # station/tools n'a pas de __init__.py : la découverte ci-dessus n'y descend pas.
        # -X utf8 : ces outils affichent des caractères hors cp1252 (échec si la sortie est redirigée).
        Run-Step "Tests Python (station/tools)" {
            & $Python -X utf8 -m unittest discover -s station/tools -p "test_*.py"
        }
    }

    if ($Scope -in @("all", "app")) {
        Push-Location (Join-Path $RepoRoot "app")
        try {
            Run-Step "Flutter analyze" { flutter analyze }

            Write-Host "`n=== Audit d'isolation Web / Android ===" -ForegroundColor Cyan
            $libFiles = Get-ChildItem -Path "lib" -Filter "*.dart" -Recurse
            $isolation = @(
                $libFiles | Select-String -Pattern "import 'dart:io'" -SimpleMatch
                $libFiles | Where-Object { $_.Name -ne "probe_link_usb.dart" } | Select-String -Pattern "^import 'package:usb_serial"
                $libFiles | Where-Object { $_.Name -notlike "*_web.dart" } | Select-String -Pattern "^import '(package:web/|dart:js_interop)"
            )
            if ($isolation) {
                $isolation | ForEach-Object { Write-Host "$($_.Path):$($_.LineNumber) $($_.Line)" -ForegroundColor Red }
                Write-Error "Import de plateforme hors de son module (dart:io, usb_serial, package:web)."
                exit 1
            }
            Write-Host "OK : zero dart:io, usb_serial confine a probe_link_usb.dart, package:web aux *_web.dart." -ForegroundColor Green

            $dartTests = Get-ChildItem -Path "test" -Filter "*_test.dart" -Recurse -ErrorAction SilentlyContinue
            if ($dartTests) {
                $browserTests = $dartTests | Where-Object { Select-String -Path $_.FullName -Pattern "@TestOn\('browser'\)" -Quiet }
                $vmTests = $dartTests | Where-Object { -not (Select-String -Path $_.FullName -Pattern "@TestOn\('browser'\)" -Quiet) }
                if ($vmTests) { Run-Step "Flutter test (VM)" { flutter test @($vmTests.FullName) } }
                if ($browserTests) { Write-Host "[INFO] Tests @TestOn(browser) ignores (driver Chrome Flutter bloque -> verification via Playwright MCP)." -ForegroundColor Yellow }
            }

            if ($BuildWeb -or $Scope -eq "all") {
                Run-Step "Flutter build web (100 % hors ligne)" {
                    flutter build web --release --no-web-resources-cdn
                }

                Write-Host "`n=== Audit hors-ligne (zero CDN) ===" -ForegroundColor Cyan
                $pubspecHit = Select-String -Path "pubspec.yaml" -Pattern "google_fonts" -ErrorAction SilentlyContinue
                $webFiles = @("build\web\index.html", "build\web\flutter_bootstrap.js") | Where-Object { Test-Path $_ }
                $cdnHits = Select-String -Path $webFiles `
                    -Pattern "fonts\.googleapis\.com|fonts\.gstatic\.com|unpkg\.com|jsdelivr\.net" `
                    -ErrorAction SilentlyContinue

                if ($pubspecHit -or $cdnHits) {
                    $pubspecHit | ForEach-Object { Write-Host $_.Line -ForegroundColor Red }
                    $cdnHits | Select-Object -First 5 | ForEach-Object { Write-Host $_.Line -ForegroundColor Red }
                    Write-Error "Reference CDN detectee dans pubspec.yaml ou build/web !"
                    exit 1
                }
                if (-not (Test-Path "build\web\canvaskit")) {
                    Write-Error "Dossier local build\web\canvaskit absent (--no-web-resources-cdn requis)."
                    exit 1
                }
                Write-Host "OK : zero CDN dans pubspec/index/bootstrap et CanvasKit embarque localement." -ForegroundColor Green
            }

            if ($BuildApk) {
                Run-Step "Flutter build apk (release, armeabi-v7a)" {
                    flutter build apk --release --target-platform android-arm
                }
                Write-Host "`n=== Audit APK (permissions, ABI, MP3) ===" -ForegroundColor Cyan
                $apk = "build\app\outputs\flutter-apk\app-release.apk"
                $sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, (Join-Path $env:LOCALAPPDATA "Android\Sdk")) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
                $aapt = Get-ChildItem -Path (Join-Path $sdk "build-tools") -Filter "aapt.exe" -Recurse -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
                if (-not $aapt) { Write-Error "aapt.exe introuvable dans le SDK Android."; exit 1 }
                $badging = & $aapt.FullName dump badging $apk
                $listing = & $aapt.FullName list -v $apk
                if ($badging -match "android.permission.INTERNET") { Write-Error "Permission INTERNET presente dans l'APK."; exit 1 }
                $abis = ($badging | Select-String "native-code:").Line
                if ($abis -notmatch "'armeabi-v7a'" -or $abis -match "arm64|x86") { Write-Error "ABI inattendue : $abis"; exit 1 }
                $mp3 = $listing | Select-String "assets/flutter_assets/assets/audio/.*\.mp3"
                if ($mp3.Count -ne 4 -or ($mp3 | Where-Object { $_.Line -match "Deflate" })) { Write-Error "Les 4 MP3 creoles doivent etre stockes non compresses."; exit 1 }
                Write-Host "OK : aucune permission INTERNET, ABI armeabi-v7a seule, 4 MP3 stockes." -ForegroundColor Green
                Write-Host "APK : $((Resolve-Path $apk).Path)" -ForegroundColor Green
            }
        } finally {
            Pop-Location
        }
    }

    Write-Host "`n[OK] Verification '$Scope' validee." -ForegroundColor Green
} finally {
    Pop-Location
}