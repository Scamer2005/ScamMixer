param(
    [string]$DriverInfName = "VirtualAudioDriver.inf"
)

$ErrorActionPreference = "Stop"

Write-Host "Checking installed OEM driver packages for ScamMixer / VirtualAudioDriver..."
$output = & pnputil.exe /enum-drivers
$publishedName = $null
$currentOem = $null

foreach ($line in $output) {
    if ($line -match "Published Name\s*:\s*(oem\d+\.inf)") {
        $currentOem = $Matches[1]
    } elseif ($line -match "Original Name\s*:\s*(VirtualAudioDriver\.inf|ScamMixerVAD\.inf)") {
        $publishedName = $currentOem
        Write-Host "Removing driver package $publishedName ($($Matches[1]))..."
        & pnputil.exe /delete-driver $publishedName /uninstall /force | Out-Null
    }
}

Write-Host "Driver cleanup completed."
