# Lancement unique de la démo BlindStorm : Station (Série COM5) + cockpit Web local.
# Usage (depuis 2026-lanterne) : .\scripts\start_demo.ps1 [-Port COM5] [-Baud 115200] [-HttpPort 8080]
# Ctrl+C arrête la Station et le serveur HTTP.
param(
    [string]$Port = "COM5",
    [int]$Baud = 115200,
    [int]$HttpPort = 8080
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$Python = Join-Path $RepoRoot "station\.venv\Scripts\python.exe"
if (-not (Test-Path $Python)) { $Python = "python" }
$WebDir = Join-Path $RepoRoot "app\build\web"

if (-not (Test-Path (Join-Path $WebDir "index.html"))) {
    Write-Error "Build Web absent : lancez d'abord .\scripts\verify.ps1 -Scope app -BuildWeb"
    exit 1
}

# 1. Le port Série doit être libre (moniteur PlatformIO, autre Station…).
$serial = New-Object System.IO.Ports.SerialPort $Port, $Baud
try {
    $serial.Open()
    $serial.Close()
    Write-Host "$Port libre." -ForegroundColor Green
} catch {
    Write-Error "$Port indisponible ou déjà ouvert : fermez le moniteur série / l'autre Station. ($($_.Exception.Message))"
    exit 1
} finally {
    $serial.Dispose()
}

# 2. Le port HTTP doit être libre.
if (Get-NetTCPConnection -LocalPort $HttpPort -State Listen -ErrorAction SilentlyContinue) {
    Write-Error "Port HTTP $HttpPort déjà utilisé."
    exit 1
}

$station = $null
$http = $null
try {
    $station = Start-Process -FilePath $Python -PassThru -NoNewWindow `
        -WorkingDirectory (Join-Path $RepoRoot "station") `
        -ArgumentList "main.py", "--mode", "serial", "--port", $Port, "--baud", $Baud
    $http = Start-Process -FilePath $Python -PassThru -NoNewWindow `
        -WorkingDirectory $RepoRoot `
        -ArgumentList "-m", "http.server", $HttpPort, "--bind", "127.0.0.1", "--directory", "`"$WebDir`""

    Write-Host "`nStation : ws://127.0.0.1:8765 ($Port @ $Baud bauds)" -ForegroundColor Cyan
    Write-Host "Cockpit : http://127.0.0.1:$HttpPort" -ForegroundColor Cyan
    Write-Host "Ctrl+C pour tout arrêter.`n"

    while (-not $station.HasExited -and -not $http.HasExited) {
        Start-Sleep -Milliseconds 500
    }
    if ($station.HasExited) { Write-Warning "La Station s'est arrêtée (code $($station.ExitCode))." }
    if ($http.HasExited) { Write-Warning "Le serveur HTTP s'est arrêté (code $($http.ExitCode))." }
} finally {
    foreach ($process in @($station, $http)) {
        if ($process -and -not $process.HasExited) {
            Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
        }
    }
    Write-Host "Démo arrêtée."
}
