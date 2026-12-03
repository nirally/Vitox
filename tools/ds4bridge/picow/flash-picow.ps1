<#
Vitox DS4 bridge: put the firmware on a Raspberry Pi Pico W and set up its Wi-Fi.

Easiest: double-click flash-picow.bat (next to this file) and follow the prompts.

  flash-picow.ps1                    flash the firmware, then set up Wi-Fi (asks for the network name and password)
  flash-picow.ps1 -WifiOnly          only change the Wi-Fi network (the bridge firmware is already on the Pico)
  flash-picow.ps1 -NoWifi            only flash the firmware
  flash-picow.ps1 -Ssid MyWifi       give the network name up front (the password is still asked, hidden)

The Wi-Fi name and password are sent to the Pico over its USB cable and stored in the Pico's flash. Nothing is sent
anywhere else. Works with Windows PowerShell 5.1 (built into Windows) and PowerShell 7.
#>
param(
    [string]$Uf2 = (Join-Path $PSScriptRoot 'vitox_ds4_picow.uf2'),
    [string]$Ssid = '',
    [switch]$WifiOnly,
    [switch]$NoWifi
)
$ErrorActionPreference = 'Stop'

function Say([string]$t, [string]$c = 'Gray') { Write-Host $t -ForegroundColor $c }
function Step([string]$t) { Write-Host ''; Write-Host "== $t" -ForegroundColor Cyan }

function Find-BootDrive {
    $v = Get-Volume -ErrorAction SilentlyContinue | Where-Object { $_.FileSystemLabel -eq 'RPI-RP2' -and $_.DriveLetter } | Select-Object -First 1
    if ($v) { return "$($v.DriveLetter):\" }
    return $null
}

# the bridge firmware's USB serial port (Raspberry Pi vendor 2E8A, Pico SDK serial 000A)
function Find-PicoPort {
    $d = Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue |
        Where-Object { $_.PNPDeviceID -match 'VID_2E8A&PID_000A' -and $_.Name -match '\((COM\d+)\)' } | Select-Object -First 1
    if ($d -and $d.Name -match '\((COM\d+)\)') { return $Matches[1] }
    return $null
}

function Wait-Until([scriptblock]$Test, [int]$Seconds) {
    $end = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $end) {
        $r = & $Test
        if ($r) { return $r }
        Start-Sleep -Milliseconds 500
    }
    return $null
}

function To-Hex([string]$s) {
    return (([Text.Encoding]::UTF8.GetBytes($s) | ForEach-Object { $_.ToString('x2') }) -join '')
}

Say 'Vitox DS4 bridge - Raspberry Pi Pico W setup' 'White'

# ---------------------------------------------------------------- 1. firmware
if (-not $WifiOnly) {
    if (-not (Test-Path $Uf2)) { throw "Firmware not found: $Uf2 (keep vitox_ds4_picow.uf2 next to this script)" }
    Step '1. Firmware'
    $drive = Find-BootDrive
    if (-not $drive) {
        $port = Find-PicoPort
        if ($port) {
            Say "Found a Pico running the bridge on ${port}: restarting it into update mode..."
            try { $p = New-Object System.IO.Ports.SerialPort $port, 1200; $p.Open(); Start-Sleep -Milliseconds 300; $p.Close() } catch { }
            $drive = Wait-Until { Find-BootDrive } 20
        }
    }
    if (-not $drive) {
        Say 'Put the Pico in update mode:' 'Yellow'
        Say '  1. Unplug the Pico from USB.'
        Say '  2. Hold down the small white BOOTSEL button on the Pico.'
        Say '  3. Keep holding it and plug the Pico into this PC with a USB data cable.'
        Say '  4. Let go once a drive called RPI-RP2 appears.'
        Say 'Waiting up to 3 minutes for the RPI-RP2 drive...'
        $drive = Wait-Until { Find-BootDrive } 180
        if (-not $drive) { throw 'No RPI-RP2 drive appeared. Check the cable (it must carry data, not only charge) and try again.' }
    }
    Say "Copying the firmware to $drive ..."
    Copy-Item -LiteralPath $Uf2 -Destination $drive -Force
    Say 'Copied. The Pico restarts with the bridge firmware...'
    $port = Wait-Until { Find-PicoPort } 30
    if (-not $port) { throw 'The Pico did not come back as a USB serial device. Unplug it, plug it back in, then run: flash-picow.ps1 -WifiOnly' }
    Say "Bridge firmware running (USB serial $port)." 'Green'
    Start-Sleep -Seconds 2
}

# ---------------------------------------------------------------- 2. Wi-Fi
if (-not $NoWifi) {
    Step '2. Wi-Fi'
    $port = Find-PicoPort
    if (-not $port) {
        Say 'Plug the Pico (with the bridge firmware) into this PC with a USB data cable...' 'Yellow'
        $port = Wait-Until { Find-PicoPort } 120
        if (-not $port) { throw 'No Pico bridge found on USB.' }
    }
    Say 'The Pico W only joins 2.4 GHz networks (WPA2).'
    while (-not $Ssid) { $Ssid = Read-Host 'Wi-Fi network name' }
    $sec = Read-Host 'Wi-Fi password (hidden; leave empty for an open network)' -AsSecureString
    $b = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
    try { $pass = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($b) } finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b) }
    if ($pass.Length -gt 0 -and $pass.Length -lt 8) { throw 'A WPA2 password has at least 8 characters.' }
    if ([Text.Encoding]::UTF8.GetByteCount($Ssid) -gt 32) { throw 'The network name is longer than 32 bytes.' }
    if ([Text.Encoding]::UTF8.GetByteCount($pass) -gt 64) { throw 'The password is longer than 64 bytes.' }

    $sp = New-Object System.IO.Ports.SerialPort $port, 115200
    $sp.DtrEnable = $true
    $sp.NewLine = "`n"
    $sp.Open()
    try {
        Start-Sleep -Milliseconds 500
        $null = $sp.ReadExisting()
        $sp.Write("`nWIFI $(To-Hex $Ssid) $(To-Hex $pass)`n")
        $pass = $null
        Say "Sent to the Pico. Joining '$Ssid' (up to 45 s)..."
        $end = (Get-Date).AddSeconds(45)
        $buf = ''
        $saved = $false
        $ip = $null
        while ((Get-Date) -lt $end -and -not $ip) {
            $buf += $sp.ReadExisting()
            if (-not $saved -and $buf -match '\[cfg\] error: ([^\r\n]+)') { throw "The Pico refused the setting: $($Matches[1])" }
            if (-not $saved -and $buf -match '\[cfg\] wifi saved') { $saved = $true; Say 'Saved on the Pico.' 'Green' }
            if ($saved -and $buf -match '\[wifi\] connected to .*?, IP ([0-9.]+)') { $ip = $Matches[1] }
            Start-Sleep -Milliseconds 200
        }
        if (-not $saved) { throw 'The Pico did not answer. Is the Vitox bridge firmware on it? Run this script without -WifiOnly to flash it.' }
        if (-not $ip) {
            if ($buf -match 'wrong password') { throw "Wrong password for '$Ssid'. Run: flash-picow.ps1 -WifiOnly" }
            if ($buf -match 'not found') { throw "Network '$Ssid' not found (the Pico W only sees 2.4 GHz). Run: flash-picow.ps1 -WifiOnly" }
            throw "Not connected yet. The setting is saved and the Pico keeps trying; check the name and password if its LED keeps blinking fast."
        }
        Say "Connected to '$Ssid'. The bridge is at $ip (name vitox-ds4-picow)." 'Green'
    } finally {
        $sp.Close()
    }
}

Step 'Done'
Say 'Next:' 'White'
Say '  1. Power the Pico from any USB port or charger (a USB port on the Xbox works).'
Say '     Its green LED: fast blink = joining Wi-Fi, slow blink = ready, no controller; steady = controller connected.'
Say '  2. Pair the DualShock 4 once: hold SHARE + PS until the lightbar double-blinks. The lightbar turns dim blue.'
Say '     After that, PS alone reconnects it.'
Say '  3. In Vitox: Settings > DS4 Bridge > Use a DS4 Bridge = ON. The lightbar turns green while Vitox uses it.'
