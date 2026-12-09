<#
Compile a sketch and upload it.

  .\tools\flash.ps1                    controller/ -> Nano ESP32 (board found automatically)
  .\tools\flash.ps1 -Console           ...then open the setpoint console (tools\console.ps1)
  .\tools\flash.ps1 -Sketch gateway    gateway/ -> LilyGO T-Display (or a Nano, if
                                       GATEWAY_IS_LILYGO is 0 in gateway.ino)
  .\tools\flash.ps1 -Port COM5         choose the port when it can't tell which board is which
  .\tools\flash.ps1 -CompileOnly       just check that it builds
  -Monitor                             after uploading, show the board's USB output (Esc to quit)

Close the Arduino IDE Serial Monitor and tools\console.ps1 first: the upload needs the port.
Uses the arduino-cli that comes with the Arduino IDE 2. The Nano needs "Arduino ESP32 Boards";
the LilyGO needs Espressif's "esp32" package (see the README).
#>
param(
    [string]$Sketch = "controller",
    [string]$Port,
    [switch]$CompileOnly,
    [switch]$Console,
    [switch]$Monitor
)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\common.ps1"

$repo = Split-Path $PSScriptRoot -Parent
$sketchDir = if (Test-Path $Sketch) { (Resolve-Path $Sketch).Path } else { Join-Path $repo $Sketch }
if (-not (Test-Path $sketchDir)) { throw "Sketch folder not found: $sketchDir" }

$cli = Find-ArduinoCli
if (-not $cli) { throw "arduino-cli not found. Install the Arduino IDE 2 (it includes arduino-cli)." }

# Which board: the gateway goes on the LilyGO while GATEWAY_IS_LILYGO is 1, everything else on the Nano
$ino = Join-Path $sketchDir ((Split-Path $sketchDir -Leaf) + ".ino")
$lilygo = (Test-Path $ino) -and (Select-String -Path $ino -Pattern '^\s*#define\s+GATEWAY_IS_LILYGO\s+1' -Quiet)
$boardFqbn = if ($lilygo) { $LilygoFqbn } else { $Fqbn }
$boardName = if ($lilygo) { "LilyGO T-Display (ESP32)" } else { "Nano ESP32" }

if ($lilygo) {
    $installed = (& $cli core list --format json) -join "`n"
    if ($installed -notmatch '"esp32:esp32"') {
        throw "The LilyGO needs Espressif's ESP32 board package, which isn't installed. See the README (Getting started)."
    }
    if (-not (Test-Path (Join-Path $sketchDir "arduino_secrets.h"))) {
        throw "gateway\arduino_secrets.h is missing. Copy arduino_secrets.example.h to arduino_secrets.h and fill it in."
    }
}

if (-not $CompileOnly -and -not $Port) {
    $Port = if ($lilygo) { Find-LilygoPort -Cli $cli } else { Find-NanoPort -Cli $cli }
}

Write-Host "Compiling $sketchDir for $boardName..." -ForegroundColor Cyan
$extra = if ($lilygo) { @("--additional-urls", $EspressifIndex) } else { @() }
& $cli compile --fqbn $boardFqbn @extra $sketchDir
if ($LASTEXITCODE -ne 0) { throw "Compile failed (see the errors above)." }
if ($CompileOnly) { Write-Host "Compiled OK." -ForegroundColor Green; return }

Write-Host "Uploading to $boardName on $Port..." -ForegroundColor Cyan
& $cli upload --fqbn $boardFqbn --port $Port $sketchDir
if ($LASTEXITCODE -ne 0) {
    if ($lilygo) {
        throw "Upload failed. Is a Serial Monitor open on $Port? If it says 'Failed to connect', hold the LilyGO's BOOT button (GPIO 0), press RST, release BOOT, and try again. Unplug the wire on GPIO 12 while flashing if it still fails (see the README)."
    }
    throw "Upload failed. Is the Serial Monitor still open? If it keeps failing, double-press the board's reset button (the LED pulses green) and try again."
}
Write-Host "Uploaded to $Port." -ForegroundColor Green

if ($Console) { & "$PSScriptRoot\console.ps1" -Port $Port; return }
if ($Monitor) { & "$PSScriptRoot\console.ps1" -Port $Port -ShowLink }
