<#
Live setpoint console for the controller over USB. Keys act straight away, no Enter needed.

  Up / Down       pH setpoint +0.1 / -0.1             (or w / s)
  Right / Left    stirring setpoint +50 / -50 RPM     (or e / d)
  q / a           temperature setpoint +0.5 / -0.5 C  (only does something if heating is enabled)
  p  r  t         type an exact pH / RPM / temperature, then Enter (rpm 0 = stop)
  x               stop everything (clears every setpoint)
  1 / 2           pump test: run the alkali pump (pH 10, D5) / acid pump (pH 4, D4) for 3 s
  Esc             quit (the board keeps running with its current setpoints)

  .\tools\console.ps1              board found automatically
  .\tools\console.ps1 -Port COM5
  .\tools\console.ps1 -ShowLink    also show the readings sent to the gateway every 2 s

The bottom line is the board's status, updated every second:
  TEMP set 30.0 now 24.3 C | PH set 5.00 now 6.85 | RPM set 500 now 498
"--" means no setpoint yet (that subsystem stays off) or no reading.

If the board restarts or is unplugged, the console waits for it and reconnects by itself.
The board then prints why it restarted ("Reset reason: ..."). A restart clears every setpoint.
Close the Arduino IDE Serial Monitor first: only one program can use the port.
#>
param(
    [string]$Port,
    [switch]$ShowLink
)
$ErrorActionPreference = "Stop"
. "$PSScriptRoot\common.ps1"

if (-not $Port) { $Port = Find-NanoPort -Cli (Find-ArduinoCli) }

$keys = @{
    [ConsoleKey]::UpArrow    = "w"
    [ConsoleKey]::DownArrow  = "s"
    [ConsoleKey]::RightArrow = "e"
    [ConsoleKey]::LeftArrow  = "d"
}
$passThrough = "wsedqax?12"
$prompts = @{
    "p" = @("ph",   "pH setpoint (3-7)")
    "r" = @("rpm",  "Stirring RPM (300-1000, 0 = stop)")
    "t" = @("temp", "Temperature setpoint (25-35 C)")
}

$script:statusShown = $false
$script:reconnected = $false

function Get-Width {
    try { return [Math]::Max(20, [Console]::WindowWidth - 1) } catch { return 100 }
}

# Prints a normal line above the status line
function Write-Above([string]$text, [string]$color = "") {
    if ($script:statusShown) {
        $w = Get-Width
        Write-Host -NoNewline ("`r" + "".PadRight($w) + "`r")
        $script:statusShown = $false
    }
    if ($color) { Write-Host $text -ForegroundColor $color } else { Write-Host $text }
}

function Show-Line([string]$line) {
    if ($line -match '^(TEMP|PH) set ') {
        # The status line: rewrite it in place instead of scrolling
        $w = Get-Width
        if ($line.Length -gt $w) { $line = $line.Substring(0, $w) }
        Write-Host -NoNewline ("`r" + $line.PadRight($w))
        $script:statusShown = $true
        $script:statusSeen = $true    # from now on, silence means the board was lost
        return
    }
    if ($line.StartsWith("[sent]") -and -not $ShowLink) { return }
    if ($line -match 'BROWNOUT|CRASH|WATCHDOG') { Write-Above $line "Red"; return }
    if ($line.StartsWith("Reset reason") -or $line.StartsWith("HEATING FAULT")) { Write-Above $line "Yellow"; return }
    if ($line.StartsWith("Controller ready") -and $script:reconnected) {
        Write-Above $line
        Write-Above "The board restarted, so every setpoint was cleared." "Yellow"
        $script:reconnected = $false
        return
    }
    Write-Above $line
}

# Opens the port, retrying until it appears. Returns $null if Esc is pressed while waiting.
function Connect-Board {
    while ($true) {
        $sp = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
        $sp.DtrEnable = $true   # the board's USB serial only sends once the PC "connects" (DTR)
        $sp.RtsEnable = $true
        $sp.Encoding = [System.Text.Encoding]::ASCII
        try {
            $sp.Open()
            return $sp
        } catch {
            $sp.Dispose()
        }
        while ([Console]::KeyAvailable) {
            if ([Console]::ReadKey($true).Key -eq [ConsoleKey]::Escape) { return $null }
        }
        Start-Sleep -Milliseconds 250
    }
}

Write-Host "Opening $Port... (Esc to quit)" -ForegroundColor Cyan
$serial = Connect-Board
if (-not $serial) { return }
Write-Host "Connected to $Port.  Up/Down pH  |  Right/Left RPM  |  q/a temp  |  p r t exact value  |  1/2 pump test  |  x stop all  |  Esc quit" -ForegroundColor Cyan

$buffer = ""
$lastData = Get-Date
$script:statusSeen = $false
try {
    while ($true) {
        try {
            # A board that restarts or is unplugged closes the port, or just goes quiet.
            # (PowerShell hides errors from BytesToRead, so check the port directly.)
            if (-not $serial.IsOpen) { throw [System.IO.IOException]::new("port closed") }
            $waiting = $serial.BytesToRead
            if ($null -eq $waiting) { throw [System.IO.IOException]::new("port not readable") }
            if ($waiting -eq 0 -and $script:statusSeen -and ((Get-Date) - $lastData).TotalSeconds -gt 5) {
                throw [System.IO.IOException]::new("no status line for 5 s")
            }

            if ($waiting -gt 0) {
                $lastData = Get-Date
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
                    Write-Above ""
                    $text = Read-Host $label
                    $value = 0.0
                    $ok = [double]::TryParse($text, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$value)
                    if ($ok) {
                        $serial.Write("$word $($value.ToString([Globalization.CultureInfo]::InvariantCulture))`n")
                    } elseif ($text) {
                        Write-Above "Not a number, nothing sent." "Yellow"
                    }
                }
            }
        } catch {
            # Only handle the port vanishing (board restarted or cable pulled); anything else is a real error
            $e = $_.Exception
            while ($e.InnerException) { $e = $e.InnerException }
            $portGone = (-not $serial.IsOpen) -or ($e -is [System.IO.IOException]) -or ($e -is [System.UnauthorizedAccessException])
            if (-not $portGone) { throw }

            $time = Get-Date -Format "HH:mm:ss"
            Write-Above "$time  Lost the board on $Port (it restarted or was unplugged). Waiting for it... (Esc to quit)" "Yellow"
            try { $serial.Dispose() } catch {}
            $buffer = ""
            $serial = Connect-Board
            if (-not $serial) { return }
            Write-Above "$(Get-Date -Format "HH:mm:ss")  Reconnected to $Port." "Cyan"
            $script:reconnected = $true
            $lastData = Get-Date
            continue
        }
        Start-Sleep -Milliseconds 20
    }
}
finally {
    if ($serial -and $serial.IsOpen) { $serial.Close() }
    Write-Host ""
    Write-Host "Disconnected. The board keeps running with its current setpoints." -ForegroundColor Cyan
}
