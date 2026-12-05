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
        Write-Error "ÉCHEC : $Name (code $LASTEXITCODE)"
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
                Run-Step "Flutter test" { flutter test }
            }

            if ($BuildWeb -or $Scope -eq "all") {
                Run-Step "Flutter build web (100 % hors ligne)" {
                    flutter build web --release --no-web-resources-cdn
                }

                Write-Host "`n=== Audit hors-ligne (zéro CDN) ===" -ForegroundColor Cyan
                $cdnHits = Select-String -Path "build\web\index.html","build\web\main.dart.js" `
                    -Pattern "fonts\.googleapis\.com|fonts\.gstatic\.com|unpkg\.com|jsdelivr\.net" `
                    -ErrorAction SilentlyContinue
                if ($cdnHits) {
                    $cdnHits | Select-Object -First 5 | ForEach-Object { Write-Host $_.Line -ForegroundColor Red }
                    Write-Error "Référence CDN détectée dans app/build/web !"
                    exit 1
                }
                Write-Host "OK : aucune dépendance CDN détectée." -ForegroundColor Green
            }
        } finally {
            Pop-Location
        }
    }

    Write-Host "`n[OK] Vérification '$Scope' validée." -ForegroundColor Green
} finally {
    Pop-Location
}
