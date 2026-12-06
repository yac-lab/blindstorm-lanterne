param(
    [ValidateSet("all", "firmware", "station", "app")]
    [string]$Scope = "all",
    [switch]$BuildWeb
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
        Run-Step "Tests Python (station + tools)" {
            & $Python -m unittest discover -s station -p "test_*.py"
        }
    }

    if ($Scope -in @("all", "app")) {
        Push-Location (Join-Path $RepoRoot "app")
        try {
            Run-Step "Flutter analyze" { flutter analyze }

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
        } finally {
            Pop-Location
        }
    }

    Write-Host "`n[OK] Verification '$Scope' validee." -ForegroundColor Green
} finally {
    Pop-Location
}