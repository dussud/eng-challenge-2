<#
Live setpoint console for the controller over USB. Keys act straight away, no Enter needed.

  Up / Down       pH setpoint +0.1 / -0.1             (or w / s)
  Right / Left    stirring setpoint +50 / -50 RPM     (or e / d)
  q / a           temperature setpoint +0.5 / -0.5 C  (only does something if heating is enabled)
  p  r  t         type an exact pH / RPM / temperature, then Enter (rpm 0 = stop)
  x               stop everything (clears every setpoint)
  Esc             quit (the board keeps running with its current setpoints)

  .\tools\console.ps1              board found automatically
  .\tools\console.ps1 -Port COM5
  .\tools\console.ps1 -ShowLink    also show the readings sent to the gateway every 2 s

The bottom line is the board's status, updated every second:
  TEMP set 30.0 now 24.3 C | PH set 5.00 now 6.85 | RPM set 500 now 498
"--" means no setpoint yet (that subsystem stays off) or no reading.
Close the Arduino IDE Serial Monitor first: only one program can use the port.
#>
param(
    [string]$Port,
    [switch]$ShowLink
)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\common.ps1"

if (-not $Port) { $Port = Find-NanoPort -Cli (Find-ArduinoCli) }

$serial = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$serial.DtrEnable = $true   # the board's USB serial only sends once the PC "connects" (DTR)
$serial.RtsEnable = $true
$serial.Encoding = [System.Text.Encoding]::ASCII

# The board restarts after an upload, so the port can take a few seconds to come back
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
    try { $serial.Open(); break }
    catch {
        if ((Get-Date) -gt $deadline) {
            throw "Can't open ${Port}: $($_.Exception.Message) Is the Arduino IDE Serial Monitor open?"
        }
        Start-Sleep -Milliseconds 500
    }
}

$keys = @{
    [ConsoleKey]::UpArrow    = "w"
    [ConsoleKey]::DownArrow  = "s"
    [ConsoleKey]::RightArrow = "e"
    [ConsoleKey]::LeftArrow  = "d"
}
$passThrough = "wsedqax?"
$prompts = @{
    "p" = @("ph",   "pH setpoint (3-7)")
    "r" = @("rpm",  "Stirring RPM (300-1000, 0 = stop)")
    "t" = @("temp", "Temperature setpoint (25-35 C)")
}

$statusShown = $false
function Show-Line([string]$line) {
    $width = [Math]::Max(20, [Console]::WindowWidth - 1)
    if ($line -match '^(TEMP|PH) set ') {
        # The status line: rewrite it in place instead of scrolling
        if ($line.Length -gt $width) { $line = $line.Substring(0, $width) }
        Write-Host -NoNewline ("`r" + $line.PadRight($width))
        $script:statusShown = $true
        return
    }
    if ($line.StartsWith("[sent]") -and -not $ShowLink) { return }
    if ($script:statusShown) { Write-Host ("`r" + "".PadRight($width) + "`r") -NoNewline }
    Write-Host $line
    $script:statusShown = $false
}

Write-Host "Connected to $Port.  Up/Down pH  |  Right/Left RPM  |  q/a temp  |  p r t exact value  |  x stop all  |  Esc quit" -ForegroundColor Cyan

$buffer = ""
try {
    while ($true) {
        if ($serial.BytesToRead -gt 0) {
            $buffer += $serial.ReadExisting()
            $parts = $buffer -split "`n"
            $buffer = $parts[-1]                      # keep an unfinished line for next time
            for ($i = 0; $i -lt $parts.Count - 1; $i++) {
                $line = $parts[$i].TrimEnd("`r")
                if ($line) { Show-Line $line }
            }
        }

        while ([Console]::KeyAvailable) {
            $key = [Console]::ReadKey($true)
            if ($key.Key -eq [ConsoleKey]::Escape) { return }
            $ch = [string]$key.KeyChar
            if ($keys.ContainsKey($key.Key)) {
                $serial.Write($keys[$key.Key])
            } elseif ($ch -and $passThrough.Contains($ch.ToLower())) {
                $serial.Write($ch.ToLower())
            } elseif ($ch -and $prompts.ContainsKey($ch.ToLower())) {
                $word, $label = $prompts[$ch.ToLower()]
                Write-Host ""
                $text = Read-Host $label
                $value = 0.0
                $ok = [double]::TryParse($text, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$value)
                if ($ok) {
                    $serial.Write("$word $($value.ToString([Globalization.CultureInfo]::InvariantCulture))`n")
                } elseif ($text) {
                    Write-Host "Not a number, nothing sent." -ForegroundColor Yellow
                }
                $statusShown = $false
            }
        }
        Start-Sleep -Milliseconds 20
    }
}
finally {
    if ($serial.IsOpen) { $serial.Close() }
    Write-Host ""
    Write-Host "Disconnected. The board keeps running with its current setpoints." -ForegroundColor Cyan
}
