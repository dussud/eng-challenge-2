# Shared helpers for flash.ps1 and console.ps1 (dot-sourced, not run on its own).

$Fqbn = "arduino:esp32:nano_nora"   # Arduino Nano ESP32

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

# Serial port of the connected Nano ESP32. Stops with a message if there are none or several.
function Find-NanoPort {
    param([string]$Cli)
    $ports = @()
    if ($Cli) {
        $list = (& $Cli board list --format json) -join "`n" | ConvertFrom-Json
        foreach ($p in $list.detected_ports) {
            if ($p.port.protocol -ne "serial") { continue }
            if ($p.matching_boards | Where-Object { $_.fqbn -eq $Fqbn }) { $ports += $p.port.address }
        }
    } else {
        $ports = [System.IO.Ports.SerialPort]::GetPortNames()
    }
    $ports = @($ports | Select-Object -Unique)
    if ($ports.Count -eq 1) { return $ports[0] }
    if ($ports.Count -eq 0) {
        throw "No Arduino Nano ESP32 found. Plug it in (data USB cable), or pass -Port COMx."
    }
    throw "More than one board found ($($ports -join ', ')). Choose one with -Port, e.g. -Port $($ports[0])."
}
