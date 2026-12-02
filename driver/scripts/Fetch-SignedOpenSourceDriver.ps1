param(
    [string]$OutputDir = "$PSScriptRoot\..\dist-driver"
)

$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

Write-Host "Fetching MIT-licensed SignPath-signed VirtualDrivers/Virtual-Audio-Driver release..."
$apiUrl = "https://api.github.com/repos/VirtualDrivers/Virtual-Audio-Driver/releases/latest"
$headers = @{ "User-Agent" = "ScamMixer-Build" }
if (-not [string]::IsNullOrWhiteSpace($env:GITHUB_TOKEN)) {
    $headers["Authorization"] = "Bearer $($env:GITHUB_TOKEN)"
}

$release = Invoke-RestMethod -Uri $apiUrl -Headers $headers

$zipAsset = $release.assets | Where-Object { $_.name -match "\.zip$" -and $_.name -notmatch "arm64" } | Select-Object -First 1
if ($zipAsset) {
    $zipPath = Join-Path $OutputDir $zipAsset.name
    Invoke-WebRequest -Uri $zipAsset.browser_download_url -OutFile $zipPath -Headers $headers
    Expand-Archive -Path $zipPath -DestinationPath $OutputDir -Force
    Remove-Item $zipPath -Force
    Write-Host "Downloaded & extracted signed MIT Virtual Audio Driver ($($release.tag_name)) to $OutputDir"
    exit 0
}

# Fallback: download raw driver files (.inf/.sys/.cat) directly if release is not zipped
$driverAssets = $release.assets | Where-Object { $_.name -match "\.(inf|sys|cat|dll|cer)$" -and $_.name -notmatch "arm64" }
if (-not $driverAssets) {
    throw "Could not locate x64 driver assets in VirtualDrivers/Virtual-Audio-Driver ($($release.tag_name))."
}

foreach ($asset in $driverAssets) {
    $dest = Join-Path $OutputDir $asset.name
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $dest -Headers $headers
}
Write-Host "Downloaded signed MIT Virtual Audio Driver files ($($release.tag_name)) to $OutputDir"
