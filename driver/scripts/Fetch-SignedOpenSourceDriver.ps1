param(
    [string]$OutputDir = "$PSScriptRoot\..\dist-driver"
)

$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

Write-Host "Fetching MIT-licensed SignPath-signed VirtualDrivers/Virtual-Audio-Driver release..."
$apiUrl = "https://api.github.com/repos/VirtualDrivers/Virtual-Audio-Driver/releases/latest"
$headers = @{ "User-Agent" = "ScamMixer-Build" }
$release = Invoke-RestMethod -Uri $apiUrl -Headers $headers

$zipAsset = $release.assets | Where-Object { $_.name -match "\.zip$" -and $_.name -notmatch "arm64" } | Select-Object -First 1
if (-not $zipAsset) {
    throw "Could not locate x64 release archive in VirtualDrivers/Virtual-Audio-Driver."
}

$zipPath = Join-Path $OutputDir $zipAsset.name
Invoke-WebRequest -Uri $zipAsset.browser_download_url -OutFile $zipPath -Headers $headers
Expand-Archive -Path $zipPath -DestinationPath $OutputDir -Force
Remove-Item $zipPath -Force

Write-Host "Downloaded signed MIT Virtual Audio Driver ($($release.tag_name)) to $OutputDir"
