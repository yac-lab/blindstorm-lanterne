#requires -Version 5.1
<#
.SYNOPSIS
    Contrôle pré-démo BlindStorm en lecture seule sous Windows.
.DESCRIPTION
    Codes de sortie 0 (OK), 1 (FAIL), 2 (WARN). Les contrôles reflètent un instant donné.
    RepoRoot désigne le dépôt contenant les sources et le build à utiliser.
    SkipHardware permet de vérifier le Web et TCP sans interroger COM5 ni ADB.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = (Split-Path -Parent $PSScriptRoot),
    [switch]$SkipHardware
)

$ErrorActionPreference = 'Stop'
$timer = [Diagnostics.Stopwatch]::StartNew()
$counts = @{ OK = 0; WARN = 0; FAIL = 0 }
$colors = @{ OK = 'Green'; WARN = 'Yellow'; FAIL = 'Red' }

function Write-Check([string]$Status, [string]$Message) {
    $counts[$Status]++
    Write-Host "[$Status] $Message" -ForegroundColor $colors[$Status]
}

function Invoke-ReadCommand([string]$File, [string]$Arguments) {
    # Un seul budget pour l'ensemble des appels externes.
    $remaining = 4000 - [int]$timer.ElapsedMilliseconds
    if ($remaining -le 0) { throw 'Budget de temps épuisé.' }

    $info = [Diagnostics.ProcessStartInfo]::new($File, $Arguments)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true

    $process = [Diagnostics.Process]::Start($info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        $remaining = [Math]::Max(0, 4000 - [int]$timer.ElapsedMilliseconds)
        if (-not $process.WaitForExit($remaining)) {
            if (-not $process.HasExited) { $process.Kill() }
            throw 'Délai de réponse dépassé.'
        }

        $remaining = [Math]::Max(0, 4000 - [int]$timer.ElapsedMilliseconds)
        if (-not [Threading.Tasks.Task]::WaitAll(@($stdout, $stderr), $remaining)) {
            throw 'Sortie incomplète dans le délai imparti.'
        }
        [pscustomobject]@{ Output = $stdout.Result; ErrorText = $stderr.Result; Code = $process.ExitCode }
    } finally {
        $process.Dispose()
    }
}

function Get-TcpRows {
    $result = Invoke-ReadCommand (Join-Path $env:SystemRoot 'System32\netstat.exe') '-ano'
    if ($result.Code -ne 0) { throw 'netstat a échoué.' }

    foreach ($line in $result.Output -split '\r?\n') {
        if ($line -match '^\s*TCP\s+(\S+):(\d+)\s+(\S+)\s+\S+\s+([1-9]\d*)\s*$') {
            [pscustomobject]@{
                Address = $Matches[1]
                Port = [int]$Matches[2]
                Listening = $Matches[3] -in @('0.0.0.0:0', '[::]:0')
                ProcessId = [int]$Matches[4]
            }
        }
    }
}

function Test-SerialPort {
    # La table des périphériques associe COM5 à son nom NT, sans ouverture du port.
    $devices = Get-Item -LiteralPath 'HKLM:\HARDWARE\DEVICEMAP\SERIALCOMM' -ErrorAction SilentlyContinue
    $deviceNames = @(if ($devices) {
        @($devices.GetValueNames() | Where-Object { $devices.GetValue($_) -eq 'COM5' })
    })
    if (-not $deviceNames) {
        Write-Check FAIL 'COM5 absent de la table des ports série.'
        return
    }

    # Handle est facultatif. Ne jamais l'installer, l'élever ou accepter sa licence ici.
    $eula = Get-ItemProperty -LiteralPath 'HKCU:\Software\Sysinternals\Handle' -Name EulaAccepted -ErrorAction SilentlyContinue
    $handle = Get-Command handle64.exe, handle.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    try {
        $principal = [Security.Principal.WindowsPrincipal]::new($identity)
        $isAdmin = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    } finally {
        $identity.Dispose()
    }

    if (-not ($isAdmin -and $eula.EulaAccepted -eq 1 -and $handle) -or $deviceNames.Count -ne 1) {
        Write-Check WARN 'COM5 présent. Occupation indéterminée sans inventaire des handles.'
        return
    }

    $deviceName = $deviceNames[0]
    $search = Invoke-ReadCommand $handle.Source "-nobanner -a ""$deviceName"""
    $devicePattern = [regex]::Escape($deviceName) + '\s*$'
    $owners = @($search.Output -split '\r?\n' | Where-Object {
        $_ -match $devicePattern -and $_ -match '\bpid:\s*\d+'
    })
    if ($owners.Count -gt 0) {
        Write-Check FAIL ('COM5 occupé. ' + ($owners.Trim() -join ' | '))
    } elseif ($search.Output -match '(?m)^\s*No matching handles found\.?\s*$' -or
        ($search.Code -eq 0 -and $search.Output -match '\bpid:\s*\d+')) {
        Write-Check OK 'COM5 présent. Aucun handle correspondant détecté.'
    } else {
        Write-Check WARN 'COM5 présent. Inventaire des handles indisponible.'
    }
}

function Test-WebBuild {
    $app = Join-Path $RepoRoot 'app'
    $web = Join-Path $app 'build\web'
    $main = Get-Item -LiteralPath (Join-Path $web 'main.dart.js') -ErrorAction SilentlyContinue
    if (-not $main -or $main.PSIsContainer -or $main.Length -eq 0) {
        Write-Check FAIL 'app/build/web/main.dart.js absent ou vide.'
    } else {
        $inputs = foreach ($inputPath in 'lib', 'web', 'assets', 'pubspec.yaml', 'pubspec.lock') {
            $path = Join-Path $app $inputPath
            if (Test-Path -LiteralPath $path) { Get-ChildItem -LiteralPath $path -File -Recurse -Force }
        }
        $newer = $inputs | Where-Object LastWriteTimeUtc -GT $main.LastWriteTimeUtc |
            Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
        if ($newer) {
            Write-Check WARN "Build Web plus ancien que $($newer.FullName)."
        } else {
            Write-Check OK "Build Web daté du $($main.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')), à jour selon les horodatages."
        }
    }

    $cdnPattern = '(?i)(?:https?:)?//[^/''"\s]*(?:gstatic\.com|googleapis\.com|jsdelivr\.net|unpkg\.com|cdnjs\.cloudflare\.com|cdn\.skypack\.dev|esm\.sh|cdn\.flutter\.dev|ajax\.aspnetcdn\.com)(?=[:/''"\s]|$)'
    foreach ($name in 'index.html', 'flutter_bootstrap.js') {
        $path = Join-Path $web $name
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
            Write-Check FAIL "$name absent du build Web."
            continue
        }

        $content = [IO.File]::ReadAllText($path)
        $remoteCanvasKit = $content -match '(?i)canvasKitBaseUrl\s*:\s*[''"](?:https?:)?//'
        if ($remoteCanvasKit) {
            Write-Check FAIL "$name configure un CanvasKit distant."
            continue
        }
        if ($name -eq 'flutter_bootstrap.js' -and $content -match '"useLocalCanvasKit"\s*:\s*true' -and
            $content -match 'canvasKitBaseUrl\s*:\s*[''"](?:\./)?canvaskit/[''"]') {
            # Le moteur Flutter garde cette branche CDN inactive dans le chargeur généré.
            $content = $content.Replace('https://www.gstatic.com/flutter-canvaskit', '')
        }
        $hit = [regex]::Match($content, $cdnPattern)
        $externalAsset = $name -eq 'index.html' -and
            $content -match '(?is)<(?:script|link)\b[^>]*\b(?:src|href)\s*=\s*[''"](?:https?:)?//'
        if ($hit.Success -or $externalAsset) {
            Write-Check FAIL "$name référence une ressource distante."
        } else {
            Write-Check OK "$name sans URL CDN active détectée."
        }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $web 'canvaskit\canvaskit.wasm') -PathType Leaf)) {
        Write-Check FAIL 'CanvasKit local absent du build Web.'
    }
}

function Test-Android($TcpRows) {
    $adb = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
    if (-not (Test-Path -LiteralPath $adb -PathType Leaf)) {
        Write-Check WARN 'adb.exe absent du SDK Android local.'
        return
    }

    $localServer = $TcpRows | Where-Object { $_.Listening -and $_.Port -eq 5037 -and
        $_.Address -in @('127.0.0.1', '0.0.0.0') } | Select-Object -First 1
    $serverProcess = if ($localServer) { Get-Process -Id $localServer.ProcessId -ErrorAction SilentlyContinue }
    if (-not $serverProcess -or $serverProcess.Path -ne $adb) {
        Write-Check WARN 'Serveur ADB du SDK local indisponible. Contrôles Android omis.'
        return
    }

    $localArgs = '-H 127.0.0.1 -P 5037'
    $listed = Invoke-ReadCommand $adb "$localArgs devices -l"
    if ($listed.Code -ne 0 -or $listed.Output -notmatch '(?m)^List of devices attached\s*$') {
        throw 'Liste des transports ADB indisponible.'
    }

    $usbIds = @()
    $remote = @()
    foreach ($line in $listed.Output -split '\r?\n') {
        if ($line -notmatch '^(\S+)\s+(device|offline|unauthorized|authorizing)\b') { continue }
        $serial = $Matches[1]
        $state = $Matches[2]
        if ($serial -match ':|_adb(?:-tls-connect)?\._tcp') {
            $remote += $serial
        } elseif ($serial -notmatch '^emulator-' -and $state -eq 'device' -and
            $line -match '\btransport_id:(\d+)\b') {
            $usbIds += $Matches[1]
        }
    }

    if ($remote.Count -gt 0) {
        Write-Check WARN ('Transport ADB TCP/Wi-Fi listé. ' + ($remote -join ', '))
    } else {
        Write-Check OK 'Aucun transport ADB TCP/Wi-Fi listé.'
    }

    foreach ($transportId in $usbIds) {
        $query = 'getprop ro.product.model; dumpsys battery; echo timeout=$(settings get system screen_off_timeout); echo wireless=$(settings get global adb_wifi_enabled); echo tcp=$(getprop service.adb.tcp.port); echo persistent=$(getprop persist.adb.tcp.port)'
        $phone = Invoke-ReadCommand $adb "$localArgs -t $transportId shell ""$query"""
        if ($phone.Code -ne 0) { continue }
        if ($phone.Output -notmatch '(?im)^\s*(?:(?:motorola\s+)?moto|motorola)\s+g\s+pure\s*$') { continue }

        if ($phone.Output -match '(?im)^\s*level:\s*(\d+)\s*$' -and [int]$Matches[1] -le 100) {
            $level = [int]$Matches[1]
            $status = if ($level -lt 75) { 'WARN' } else { 'OK' }
            Write-Check $status "Moto G Pure, batterie $level % (seuil 75 %)."
        } else {
            Write-Check WARN 'Moto G Pure, batterie illisible.'
        }

        if ($phone.Output -match '(?m)^timeout=(\d+)\s*$') {
            $timeoutMs = [long]$Matches[1]
            $status = if ($timeoutMs -lt 300000) { 'WARN' } else { 'OK' }
            Write-Check $status "Moto G Pure, veille après $($timeoutMs / 1000) s (minimum 300 s)."
        } else {
            Write-Check WARN 'Moto G Pure, délai de veille illisible.'
        }

        if ($phone.Output -match '(?m)^wireless=1\s*$|^(?:tcp|persistent)=[1-9]\d*\s*$') {
            Write-Check WARN 'Moto G Pure, débogage ADB TCP/Wi-Fi activé ou configuré.'
        } elseif ($phone.Output -match '(?m)^wireless=(?:0|null)\s*$' -and
            $phone.Output -match '(?m)^tcp=(?:-1|0)?\s*$' -and
            $phone.Output -match '(?m)^persistent=(?:-1|0)?\s*$') {
            Write-Check OK 'Moto G Pure, aucun réglage ADB TCP/Wi-Fi actif détecté.'
        } else {
            Write-Check WARN 'Moto G Pure, réglages ADB TCP/Wi-Fi illisibles.'
        }
        return
    }
    Write-Check WARN 'Moto G Pure absent des transports USB autorisés.'
}

$tcpRows = @()
try {
    $tcpRows = @(Get-TcpRows)
    foreach ($port in 8080, 8765) {
        $owners = @($tcpRows | Where-Object Port -EQ $port | Select-Object -ExpandProperty ProcessId -Unique)
        if ($owners.Count) {
            Write-Check FAIL "TCP $port occupé (PID $($owners -join ', '))."
        } else {
            Write-Check OK "TCP $port libre."
        }
    }
} catch {
    Write-Check WARN "Contrôle TCP indisponible. $($_.Exception.Message)"
}
try { Test-WebBuild } catch { Write-Check FAIL "Contrôle Web interrompu. $($_.Exception.Message)" }

if ($SkipHardware) {
    Write-Check WARN 'Contrôles COM5 et ADB ignorés sur demande.'
} else {
    try { Test-SerialPort } catch { Write-Check WARN "Contrôle COM5 incomplet. $($_.Exception.Message)" }
    try { Test-Android $tcpRows } catch { Write-Check WARN "Contrôle Android incomplet. $($_.Exception.Message)" }
}

Write-Host ('Pré-démo · {0} OK, {1} WARN, {2} FAIL · {3:N2} s' -f
    $counts.OK, $counts.WARN, $counts.FAIL, $timer.Elapsed.TotalSeconds)
if ($counts.FAIL) { exit 1 }
if ($counts.WARN) { exit 2 }
exit 0
