param(
    [string]$DriverDir = "$PSScriptRoot\..\dist-driver"
)

$ErrorActionPreference = "Continue"

$pnputil = Join-Path $env:WINDIR "Sysnative\pnputil.exe"
if (-not (Test-Path $pnputil)) {
    $pnputil = Join-Path $env:WINDIR "System32\pnputil.exe"
}

$usbipExe = Join-Path $DriverDir "usbip.exe"
$devnodeExe = Join-Path $DriverDir "devnode.exe"

# Detach any active local 127.0.0.1 virtual audio attachments first
if (Test-Path $usbipExe) {
    try {
        Push-Location $DriverDir
        $portOut = & $usbipExe port 2>$null
        $curPort = $null
        foreach ($line in $portOut) {
            if ($line -match "Port\s+(\d+):") {
                $curPort = $Matches[1]
            } elseif ($curPort -ne $null -and $line -match "127\.0\.0\.1" -and $line -match "1-1") {
                & $usbipExe detach -p $curPort | Out-Null
                $curPort = $null
            }
        }
    } finally {
        Pop-Location
    }
}

# Remove root-enumerated USBIP UDE device node(s)
if (Test-Path $devnodeExe) {
    try {
        Push-Location $DriverDir
        & $devnodeExe remove "ROOT\USBIP_WIN2\UDE" root 2>$null | Out-Null
    } finally {
        Pop-Location
    }
}

$udeNodes = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object {
    $_.InstanceId -like "*USBIP_WIN2*" -or $_.FriendlyName -like "*USBip 3.X Emulated Host Controller*"
}
foreach ($node in $udeNodes) {
    Write-Host "Removing device node: $($node.InstanceId)"
    & $pnputil /remove-device "`"$($node.InstanceId)`"" /subtree 2>$null | Out-Null
}

Write-Host "Removing installed OEM driver packages for ScamMixer..."
$output = & $pnputil /enum-drivers
$currentOem = $null

foreach ($line in $output) {
    if ($line -match "Published Name\s*:\s*(oem\d+\.inf)") {
        $currentOem = $Matches[1]
    } elseif ($line -match "Original Name\s*:\s*(usbip2_ude\.inf|usbip2_filter\.inf|VirtualAudioDriver\.inf|ScamMixerVAD\.inf)") {
        Write-Host "Removing driver package $currentOem ($($Matches[1]))..."
        & $pnputil /delete-driver $currentOem /uninstall /force | Out-Null
    }
}

Write-Host "Driver cleanup completed."
