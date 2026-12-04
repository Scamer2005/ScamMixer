param(
    [string]$OutputDir = "$PSScriptRoot\..\dist-driver"
)

$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

$baseUrl = "https://raw.githubusercontent.com/SnowCrescenter-tech/submixr/main/installer/driver"
$requiredFiles = @(
    "usbip2_ude.sys",
    "usbip2_ude.inf",
    "usbip2_ude.cat",
    "usbip2_filter.sys",
    "usbip2_filter.inf",
    "usbip2_filter.cat",
    "devnode.exe",
    "usbip.exe",
    "libusbip.dll",
    "resources.dll",
    "SHA256SUMS.txt"
)

function Invoke-DownloadWithRetry {
    param(
        [string]$Uri,
        [string]$OutFile
    )
    for ($attempt = 1; $attempt -le 4; $attempt++) {
        try {
            Invoke-WebRequest -Uri $Uri -OutFile $OutFile -UseBasicParsing -TimeoutSec 60
            return
        } catch {
            if ($attempt -eq 4) {
                throw "Failed to download $Uri after 4 attempts: $_"
            }
            Start-Sleep -Seconds (2 * $attempt)
        }
    }
}

Write-Host "Fetching Microsoft WHQL-signed BSD-2-Clause usbip-win2 driver package..."
foreach ($file in $requiredFiles) {
    $dest = Join-Path $OutputDir $file
    Invoke-DownloadWithRetry -Uri "$baseUrl/$file" -OutFile $dest
}

# Verify SHA-256 checksums for every driver artifact
$sumsPath = Join-Path $OutputDir "SHA256SUMS.txt"
$expectedHashes = @{}
foreach ($line in (Get-Content -Path $sumsPath)) {
    if ($line -match "^\s*([0-9A-Fa-f]{64})\s+\*?(.+?)\s*$") {
        $expectedHashes[$Matches[2].Trim()] = $Matches[1].ToUpperInvariant()
    }
}

foreach ($file in $requiredFiles) {
    if ($file -eq "SHA256SUMS.txt") { continue }
    if (-not $expectedHashes.ContainsKey($file)) {
        throw "SHA256SUMS.txt is missing entry for $file"
    }
    $actual = (Get-FileHash -Path (Join-Path $OutputDir $file) -Algorithm SHA256).Hash.ToUpperInvariant()
    $expected = $expectedHashes[$file]
    if ($actual -ne $expected) {
        throw "SHA-256 checksum mismatch for $file (expected $expected, got $actual)"
    }
}

# Verify Microsoft WHQL catalog signatures on Windows hosts
foreach ($catFile in @("usbip2_ude.cat", "usbip2_filter.cat")) {
    $catPath = Join-Path $OutputDir $catFile
    $sig = Get-AuthenticodeSignature -FilePath $catPath
    if ($sig.Status -ne [System.Management.Automation.SignatureStatus]::Valid) {
        throw "Driver catalog signature invalid for ${catFile}: $($sig.Status) - $($sig.StatusMessage)"
    }
    Write-Host "Verified WHQL catalog signature: $catFile ($($sig.SignerCertificate.Subject))"
}

Write-Host "Downloaded and verified WHQL-signed usbip-win2 driver files in $OutputDir"
