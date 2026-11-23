<#
.SYNOPSIS
    Interactive Serial Monitor & CLI Terminal for Gyro Mouse Base.

.DESCRIPTION
    Communicates directly with the ESP32-S3 Gyro-Mouse firmware over USB CDC
    serial. Runs in standard Windows PowerShell 5.1+ and PowerShell 7+ without
    requiring any external software, Python, or third-party modules.

.PARAMETER Port
    Optional COM port (e.g. COM3). If omitted, the script auto-detects the
    ESP32-S3 by USB Vendor ID (VID 303A) or prompts if multiple ports exist.

.PARAMETER BaudRate
    Baud rate for serial communication. Defaults to 115200.

.PARAMETER List
    List all detected serial COM ports and exit.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\monitor.ps1

.EXAMPLE
    .\monitor.ps1 -Port COM4
#>

[CmdletBinding()]
param(
    [Parameter(Position = 0, Mandatory = $false)]
    [string]$Port,

    [Parameter(Mandatory = $false)]
    [int]$BaudRate = 115200,

    [Parameter(Mandatory = $false)]
    [switch]$List
)

# Ensure System.IO.Ports assembly is loaded (.NET 4.5+ / PowerShell 5.1 & 7)
Add-Type -AssemblyName System.IO.Ports -ErrorAction SilentlyContinue

function Get-SerialDevices {
    <#
    .SYNOPSIS
        Discovers serial COM ports and detects ESP32-S3 devices.
    #>
    $devices = @()

    # Query PnP devices via CIM / WMI
    $pnpList = @()
    try {
        $pnpList = Get-CimInstance Win32_PnPEntity -ErrorAction Stop |
            Where-Object {
                $_.PNPClass -eq 'Ports' -or
                $_.ClassGuid -eq '{4d36e978-e325-11ce-bfc1-08002be10318}'
            }
    } catch {
        try {
            $pnpList = Get-WmiObject Win32_PnPEntity -ErrorAction SilentlyContinue |
                Where-Object { $_.PNPClass -eq 'Ports' }
        } catch {}
    }

    foreach ($dev in $pnpList) {
        $portMatch = $null
        if ($dev.Caption -match '\((COM\d+)\)') {
            $portMatch = $Matches[1]
        } elseif ($dev.Name -match '\((COM\d+)\)') {
            $portMatch = $Matches[1]
        }

        if ($portMatch) {
            $isEsp = ($dev.DeviceID -match 'VID_303A') -or
                     ($dev.Manufacturer -match 'Espressif') -or
                     ($dev.Description -match 'Espressif')
            $devices += [PSCustomObject]@{
                Port        = $portMatch
                Description = $dev.Caption
                IsEspressif = [bool]$isEsp
                DeviceID    = $dev.DeviceID
            }
        }
    }

    # Include any serial ports recognized by .NET not caught by PnP query
    try {
        $rawPorts = [System.IO.Ports.SerialPort]::GetPortNames() |
            Sort-Object -Unique
        foreach ($rp in $rawPorts) {
            if (-not ($devices | Where-Object { $_.Port -eq $rp })) {
                $devices += [PSCustomObject]@{
                    Port        = $rp
                    Description = "Serial Device ($rp)"
                    IsEspressif = $false
                    DeviceID    = "N/A"
                }
            }
        }
    } catch {}

    return $devices
}

function Select-TargetPort {
    param([string]$SpecifiedPort)

    if ($SpecifiedPort) {
        if ($SpecifiedPort -notmatch '^COM\d+$' -and $SpecifiedPort -match '^\d+$') {
            $SpecifiedPort = "COM$SpecifiedPort"
        }
        return $SpecifiedPort
    }

    Write-Host "[SCAN] Scanning for connected serial devices..." -ForegroundColor Cyan
    $devices = Get-SerialDevices

    if ($devices.Count -eq 0) {
        Write-Host "[ERROR] No serial COM ports detected." -ForegroundColor Red
        Write-Host "Please ensure the Gyro-Mouse USB cable is firmly connected." -ForegroundColor Yellow
        return $null
    }

    # 1. Look for ESP32-S3 (VID 303A)
    $esp = $devices | Where-Object { $_.IsEspressif -eq $true } | Select-Object -First 1
    if ($esp) {
        Write-Host "[DETECT] Found ESP32-S3 on $($esp.Port) ($($esp.Description))" -ForegroundColor Green
        return $esp.Port
    }

    # 2. Single COM port fallback
    if ($devices.Count -eq 1) {
        $single = $devices[0]
        Write-Host "[DETECT] Auto-selecting single COM port: $($single.Port) ($($single.Description))" -ForegroundColor Green
        return $single.Port
    }

    # 3. Multiple ports prompt
    Write-Host "`nMultiple serial ports found:" -ForegroundColor Yellow
    for ($i = 0; $i -lt $devices.Count; $i++) {
        Write-Host ("  [{0}] {1} - {2}" -f ($i + 1), $devices[$i].Port, $devices[$i].Description)
    }

    while ($true) {
        $choice = Read-Host "`nSelect port [1-$($devices.Count)] (or 'q' to quit)"
        if ($choice -match '^[qQ]$') {
            return $null
        }
        if ($choice -match '^\d+$') {
            $idx = [int]$choice - 1
            if ($idx -ge 0 -and $idx -lt $devices.Count) {
                return $devices[$idx].Port
            }
        }
        Write-Host "Invalid selection. Please enter a number between 1 and $($devices.Count)." -ForegroundColor Red
    }
}

# Handle -List switch
if ($List) {
    Write-Host "Detected Serial Ports:" -ForegroundColor Cyan
    $devs = Get-SerialDevices
    if ($devs.Count -eq 0) {
        Write-Host "  (None found)" -ForegroundColor Yellow
    } else {
        $devs | Format-Table -Property Port, IsEspressif, Description -AutoSize
    }
    exit 0
}

# Resolve active port
$targetPort = Select-TargetPort -SpecifiedPort $Port
if (-not $targetPort) {
    exit 1
}

Write-Host "[CONNECT] Opening $targetPort at $BaudRate baud..." -ForegroundColor Cyan

# Create and configure SerialPort object
$serial = New-Object System.IO.Ports.SerialPort
$serial.PortName = $targetPort
$serial.BaudRate = $BaudRate
$serial.Parity = [System.IO.Ports.Parity]::None
$serial.DataBits = 8
$serial.StopBits = [System.IO.Ports.StopBits]::One
$serial.Handshake = [System.IO.Ports.Handshake]::None
$serial.ReadTimeout = 200
$serial.WriteTimeout = 200

# Critical for ESP32-S3 USB CDC ACM: DTR and RTS must be enabled
$serial.DtrEnable = $true
$serial.RtsEnable = $true

$treatCtrlCBackup = $false
try {
    $treatCtrlCBackup = [Console]::TreatControlCAsInput
} catch {}

try {
    $serial.Open()
    $serial.DtrEnable = $true
    $serial.RtsEnable = $true
    Start-Sleep -Milliseconds 250

    # Request help menu from firmware
    $serial.Write("h")

    Write-Host "=================================================================" -ForegroundColor Green
    Write-Host "       GYRO MOUSE BASE: Interactive Serial CLI (PowerShell)      " -ForegroundColor Green
    Write-Host "=================================================================" -ForegroundColor Green
    Write-Host " Connected to: $targetPort ($BaudRate baud)" -ForegroundColor Gray
    Write-Host " Keystroke passthrough active. Press 'h' for menu, 'q' to quit." -ForegroundColor Gray
    Write-Host "=================================================================`n" -ForegroundColor Green

    try {
        [Console]::TreatControlCAsInput = $true
    } catch {}

    $running = $true

    while ($running -and $serial.IsOpen) {
        # 1. Read pending data from device
        try {
            if ($serial.BytesToRead -gt 0) {
                $incoming = $serial.ReadExisting()
                if ($incoming.Contains([char]4)) {
                    # Firmware requested exit (\x04)
                    $incoming = $incoming.Replace([string][char]4, "")
                    [Console]::Write($incoming)
                    $running = $false
                    break
                }
                [Console]::Write($incoming)
            }
        } catch [System.IO.IOException] {
            Write-Host "`n[DISCONNECTED] Device connection lost." -ForegroundColor Red
            break
        } catch {}

        # 2. Capture and forward user keystroke
        try {
            if ([Console]::KeyAvailable) {
                $key = [Console]::ReadKey($true)

                # Local disconnect shortcuts: Ctrl+C (char 3) or Ctrl+] (char 29)
                if ($key.KeyChar -eq [char]3 -or $key.KeyChar -eq [char]29) {
                    Write-Host "`n[EXIT] Exiting session..." -ForegroundColor Yellow
                    # Notify firmware session close
                    try { $serial.Write("q") } catch {}
                    $running = $false
                    break
                }

                # Forward character directly to device
                if ($key.KeyChar -ne [char]0) {
                    $serial.Write([string]$key.KeyChar)
                }
            }
        } catch {
            # Stdin not an interactive console; fallback read
            Start-Sleep -Milliseconds 50
        }

        Start-Sleep -Milliseconds 10
    }
} catch [System.UnauthorizedAccessException] {
    Write-Host "`n[ERROR] Access denied to $targetPort." -ForegroundColor Red
    Write-Host "The port may already be open in another application or monitor." -ForegroundColor Yellow
} catch {
    Write-Host "`n[ERROR] $($_.Exception.Message)" -ForegroundColor Red
} finally {
    # Restore console state
    try {
        [Console]::TreatControlCAsInput = $treatCtrlCBackup
    } catch {}

    # Ensure port is cleanly closed and disposed
    if ($serial) {
        if ($serial.IsOpen) {
            try { $serial.Close() } catch {}
        }
        try { $serial.Dispose() } catch {}
    }

    Write-Host "`n[MONITOR] Closed serial session." -ForegroundColor Green
}
