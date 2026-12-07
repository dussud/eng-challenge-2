<#
Compile a sketch and upload it to the Arduino Nano ESP32.

  .\tools\flash.ps1                    compile and upload controller/ (board found automatically)
  .\tools\flash.ps1 -Console           ...then open the setpoint console (tools\console.ps1)
  .\tools\flash.ps1 -Port COM5         choose the board when more than one is plugged in
  .\tools\flash.ps1 -Sketch gateway    another sketch folder (gateway, tests\thermistor_logger, ...)
  .\tools\flash.ps1 -CompileOnly       just check that it builds

Close the Arduino IDE Serial Monitor and tools\console.ps1 first: the upload needs the port.
Uses the arduino-cli that comes with the Arduino IDE 2, and its installed "Arduino ESP32 Boards".
#>
param(
    [string]$Sketch = "controller",
    [string]$Port,
    [switch]$CompileOnly,
    [switch]$Console
)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\common.ps1"

$repo = Split-Path $PSScriptRoot -Parent
$sketchDir = if (Test-Path $Sketch) { (Resolve-Path $Sketch).Path } else { Join-Path $repo $Sketch }
if (-not (Test-Path $sketchDir)) { throw "Sketch folder not found: $sketchDir" }

$cli = Find-ArduinoCli
if (-not $cli) { throw "arduino-cli not found. Install the Arduino IDE 2 (it includes arduino-cli)." }

if (-not $CompileOnly -and -not $Port) { $Port = Find-NanoPort -Cli $cli }

Write-Host "Compiling $sketchDir for Nano ESP32..." -ForegroundColor Cyan
& $cli compile --fqbn $Fqbn $sketchDir
if ($LASTEXITCODE -ne 0) { throw "Compile failed (see the errors above)." }
if ($CompileOnly) { Write-Host "Compiled OK." -ForegroundColor Green; return }

Write-Host "Uploading to $Port..." -ForegroundColor Cyan
& $cli upload --fqbn $Fqbn --port $Port $sketchDir
if ($LASTEXITCODE -ne 0) {
    throw "Upload failed. Is the Serial Monitor still open? If it keeps failing, double-press the board's reset button (the LED pulses green) and try again."
}
Write-Host "Uploaded to $Port." -ForegroundColor Green

if ($Console) { & "$PSScriptRoot\console.ps1" -Port $Port }
