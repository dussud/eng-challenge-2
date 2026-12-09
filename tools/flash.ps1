<#
Compile a sketch and upload it.

  .\tools\flash.ps1                    controller/ -> Nano ESP32 (board found automatically)
  .\tools\flash.ps1 -Console           ...then open the setpoint console (tools\console.ps1)
  .\tools\flash.ps1 -Sketch gateway    gateway/ -> the gateway Nano ESP32 (Wi-Fi details from
                                       gateway\arduino_secrets.h)
  .\tools\flash.ps1 -Port COM5         choose the port when it can't tell which board is which
  .\tools\flash.ps1 -CompileOnly       just check that it builds
  -Monitor                             after uploading, show the board's USB output (Esc to quit)

Close the Arduino IDE Serial Monitor and tools\console.ps1 first: the upload needs the port.
Both boards are Nano ESP32s: plug in one at a time, or pass -Port. Uses the arduino-cli that comes
with the Arduino IDE 2, with the "Arduino ESP32 Boards" package installed.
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

$boardFqbn = $Fqbn
$boardName = "Nano ESP32"

if ((Test-Path (Join-Path $sketchDir "arduino_secrets.example.h")) -and -not (Test-Path (Join-Path $sketchDir "arduino_secrets.h"))) {
    throw "gateway\arduino_secrets.h is missing. Copy arduino_secrets.example.h to arduino_secrets.h and fill in the hotspot and MQTT details."
}

if (-not $CompileOnly -and -not $Port) {
    $Port = Find-NanoPort -Cli $cli
}

Write-Host "Compiling $sketchDir for $boardName..." -ForegroundColor Cyan
& $cli compile --fqbn $boardFqbn $sketchDir
if ($LASTEXITCODE -ne 0) { throw "Compile failed (see the errors above)." }
if ($CompileOnly) { Write-Host "Compiled OK." -ForegroundColor Green; return }

Write-Host "Uploading to $boardName on $Port..." -ForegroundColor Cyan
& $cli upload --fqbn $boardFqbn --port $Port $sketchDir
if ($LASTEXITCODE -ne 0) {
    throw "Upload failed. Is the Serial Monitor still open? If it keeps failing, double-press the board's reset button (the LED pulses green) and try again."
}
Write-Host "Uploaded to $Port." -ForegroundColor Green

if ($Console) { & "$PSScriptRoot\console.ps1" -Port $Port; return }
if ($Monitor) { & "$PSScriptRoot\console.ps1" -Port $Port -ShowLink }
