<#
Start the Node-RED dashboard on this laptop.

  .\tools\dashboard.ps1            start Node-RED and open the dashboard in the browser
  .\tools\dashboard.ps1 -NoBrowser just start Node-RED

Dashboard: http://localhost:1880/dashboard     Editor: http://localhost:1880
Ctrl+C stops it. Recordings (dashboard: Data recording) are written to data\<name>.jsonl.

Node-RED connects to the same MQTT broker as the gateway. The broker login is read from
gateway\arduino_secrets.h, so the two always match; it is written to
nodered\bioreactor-flow_cred.json, which git ignores.
First time on a laptop: npm install -g node-red, then run this script (it installs the
dashboard plugin into nodered\ if it is missing).
#>
param([switch]$NoBrowser)
$ErrorActionPreference = "Stop"

$repo = Split-Path $PSScriptRoot -Parent
$userDir = Join-Path $repo "nodered"
$secrets = Join-Path $repo "gateway\arduino_secrets.h"

if (-not (Get-Command node-red -ErrorAction SilentlyContinue)) {
    throw "Node-RED isn't installed. Run: npm install -g node-red"
}
if (-not (Test-Path (Join-Path $userDir "node_modules\@flowfuse\node-red-dashboard"))) {
    Write-Host "Installing the dashboard plugin into nodered\..." -ForegroundColor Cyan
    Push-Location $userDir
    try { npm install --no-fund --no-audit } finally { Pop-Location }
}

# MQTT login from the gateway's secrets file
if (-not (Test-Path $secrets)) {
    throw "gateway\arduino_secrets.h is missing. Copy arduino_secrets.example.h to arduino_secrets.h and fill it in."
}
$text = Get-Content $secrets -Raw
function Get-Secret([string]$name) {
    $m = [regex]::Match($text, "#define\s+$name\s+(?:`"([^`"]*)`"|(\S+))")
    if (-not $m.Success) { throw "$name not found in gateway\arduino_secrets.h" }
    if ($m.Groups[1].Success) { return $m.Groups[1].Value } else { return $m.Groups[2].Value }
}
$mqttHost = Get-Secret "SECRET_MQTT_HOST"
$mqttPort = Get-Secret "SECRET_MQTT_PORT"
$cred = @{ broker = @{ user = (Get-Secret "SECRET_MQTT_USER"); password = (Get-Secret "SECRET_MQTT_PASSWORD") } }
[IO.File]::WriteAllText((Join-Path $userDir "bioreactor-flow_cred.json"), ($cred | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))

# Point the flow's broker node at the same host and port as the gateway
$flowPath = Join-Path $userDir "bioreactor-flow.json"
$flowText = [IO.File]::ReadAllText($flowPath)
$flow = $flowText | ConvertFrom-Json
$broker = $flow | Where-Object { $_.id -eq "broker" }
if ($broker.broker -ne $mqttHost -or "$($broker.port)" -ne "$mqttPort") {
    $flowText = [regex]::Replace($flowText, '("id":\s*"broker",[\s\S]*?"broker":\s*)"[^"]*"', "`${1}`"$mqttHost`"")
    $flowText = [regex]::Replace($flowText, '("id":\s*"broker",[\s\S]*?"port":\s*)"[^"]*"', "`${1}`"$mqttPort`"")
    [IO.File]::WriteAllText($flowPath, $flowText, (New-Object Text.UTF8Encoding $false))
    Write-Host "Broker in the flow set to ${mqttHost}:$mqttPort (from arduino_secrets.h)." -ForegroundColor Yellow
}

Write-Host "MQTT broker: ${mqttHost}:$mqttPort" -ForegroundColor Cyan
Write-Host "Dashboard:   http://localhost:1880/dashboard   (editor: http://localhost:1880)" -ForegroundColor Green
Write-Host "Ctrl+C stops Node-RED." -ForegroundColor DarkGray
if (-not $NoBrowser) {
    # open the dashboard once Node-RED is listening
    Start-Job -ScriptBlock {
        for ($i = 0; $i -lt 60; $i++) {
            try { Invoke-WebRequest -UseBasicParsing -TimeoutSec 1 "http://localhost:1880/dashboard" | Out-Null; Start-Process "http://localhost:1880/dashboard"; return } catch { Start-Sleep -Milliseconds 500 }
        }
    } | Out-Null
}
# Recordings from the dashboard's Data recording panel go to data\<name>.jsonl
$env:BIOREACTOR_DATA_DIR = Join-Path $repo "data"
Write-Host "Recordings:  $env:BIOREACTOR_DATA_DIR" -ForegroundColor Cyan
node-red --userDir $userDir --settings (Join-Path $userDir "settings.js")
