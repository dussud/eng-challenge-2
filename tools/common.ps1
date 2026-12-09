# Shared helpers for flash.ps1 and console.ps1 (dot-sourced, not run on its own).

$Fqbn = "arduino:esp32:nano_nora"          # Arduino Nano ESP32 (controller and gateway)

# arduino-cli: the Arduino IDE's own copy first (signed by Arduino, so Windows lets it run),
# then any arduino-cli on PATH.
function Find-ArduinoCli {
    $candidates = @("$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe")
    $onPath = Get-Command arduino-cli -ErrorAction SilentlyContinue
    if ($onPath) { $candidates += $onPath.Source }
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    return $null
}

# Serial ports of connected Nano ESP32s (recognised by arduino-cli)
function Get-NanoPorts {
    param([string]$Cli)
    $ports = @()
    $list = (& $Cli board list --format json) -join "`n" | ConvertFrom-Json
    foreach ($p in $list.detected_ports) {
        if ($p.port.protocol -ne "serial") { continue }
        if ($p.matching_boards | Where-Object { $_.fqbn -eq $Fqbn }) { $ports += $p.port.address }
    }
    return @($ports | Select-Object -Unique)
}

function Select-OnePort {
    param([string[]]$Ports, [string]$What)
    $Ports = @($Ports)
    if ($Ports.Count -eq 1) { return $Ports[0] }
    if ($Ports.Count -eq 0) {
        throw "No $What found. Plug it in with a data USB cable (not a charge-only one), or pass -Port COMx."
    }
    throw "More than one $What found ($($Ports -join ', ')). Choose one with -Port, e.g. -Port $($Ports[0])."
}

# Serial port of the connected Nano ESP32. Stops with a message if there are none or several.
function Find-NanoPort {
    param([string]$Cli)
    $ports = if ($Cli) { Get-NanoPorts -Cli $Cli } else { [System.IO.Ports.SerialPort]::GetPortNames() }
    return Select-OnePort -Ports $ports -What "Arduino Nano ESP32"
}

