param(
    [string]$DriverDir = "$PSScriptRoot\..\dist-driver",
    [switch]$Silent
)

$ErrorActionPreference = "Stop"

$infFile = Get-ChildItem -Path $DriverDir -Filter "*.inf" -Recurse | Select-Object -First 1
if (-not $infFile) {
    throw "No .inf driver package found in $DriverDir"
}

Write-Host "Installing virtual audio driver package: $($infFile.FullName)"
$pnpArgs = @("/add-driver", "`"$($infFile.FullName)`"", "/install")
$proc = Start-Process -FilePath "pnputil.exe" -ArgumentList $pnpArgs -Wait -PassThru -NoNewWindow
if ($proc.ExitCode -ne 0 -and $proc.ExitCode -ne 3010) {
    throw "pnputil exited with code $($proc.ExitCode)"
}

# Rename virtual endpoints in Windows Multimedia Device PropertyStore so apps see
# "ScamMixer Input" and "ScamMixer Out" cleanly.
$mmDevPaths = @(
    "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render",
    "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Capture"
)

foreach ($basePath in $mmDevPaths) {
    if (-not (Test-Path $basePath)) { continue }
    Get-ChildItem $basePath | ForEach-Object {
        $propPath = Join-Path $_.PSPath "Properties"
        if (Test-Path $propPath) {
            $props = Get-ItemProperty $propPath -ErrorAction SilentlyContinue
            $desc = $props."{a45c254e-df1c-4efd-8020-67d146a850e0},2"
            if ($desc -match "Virtual Audio Driver") {
                Set-ItemProperty -Path $propPath -Name "{b3f8fa53-0004-438e-9003-51a46e139bfc},6" -Value "ScamMixer Input" -ErrorAction SilentlyContinue
            } elseif ($desc -match "Virtual Mic Driver") {
                Set-ItemProperty -Path $propPath -Name "{b3f8fa53-0004-438e-9003-51a46e139bfc},6" -Value "ScamMixer Out" -ErrorAction SilentlyContinue
            }
        }
    }
}

Write-Host "Virtual audio driver installed successfully."
