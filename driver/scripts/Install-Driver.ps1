param(
    [string]$DriverDir = "$PSScriptRoot\..\dist-driver",
    [switch]$Silent
)

$ErrorActionPreference = "Stop"

# Resolve native 64-bit pnputil.exe even if invoked from a 32-bit WOW64 process
$pnputil = Join-Path $env:WINDIR "Sysnative\pnputil.exe"
if (-not (Test-Path $pnputil)) {
    $pnputil = Join-Path $env:WINDIR "System32\pnputil.exe"
}

$udeInf = Join-Path $DriverDir "usbip2_ude.inf"
$filterInf = Join-Path $DriverDir "usbip2_filter.inf"
$devnodeExe = Join-Path $DriverDir "devnode.exe"

if (-not (Test-Path $udeInf) -or -not (Test-Path $filterInf)) {
    throw "Required usbip2 driver INF files not found in $DriverDir"
}

function Invoke-PnpUtil {
    param([string[]]$Arguments)
    $proc = Start-Process -FilePath $pnputil -ArgumentList $Arguments -Wait -PassThru -NoNewWindow
    return $proc.ExitCode
}

Write-Host "Staging USBIP upper filter extension driver: $filterInf"
$filterRc = Invoke-PnpUtil -Arguments @("/add-driver", "`"$filterInf`"", "/install")
if ($filterRc -ne 0 -and $filterRc -ne 259 -and $filterRc -ne 3010) {
    throw "pnputil failed for usbip2_filter.inf with exit code $filterRc"
}

Write-Host "Staging USBIP UDE virtual host controller driver: $udeInf"
$udeRc = Invoke-PnpUtil -Arguments @("/add-driver", "`"$udeInf`"", "/install")
if ($udeRc -ne 0 -and $udeRc -ne 259 -and $udeRc -ne 3010) {
    throw "pnputil failed for usbip2_ude.inf with exit code $udeRc"
}

function Install-RootNodeSetupApi {
    param(
        [string]$InfPath,
        [string]$HardwareId
    )
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class ScamMixerDevNodeHelper {
    private const uint DIF_REGISTERDEVICE = 0x00000019;
    private const uint DICD_GENERATE_ID = 0x00000001;
    private const uint SPDRP_HARDWAREID = 0x00000001;
    private const uint INSTALLFLAG_FORCE = 0x00000001;

    [StructLayout(LayoutKind.Sequential)]
    private struct SP_DEVINFO_DATA {
        public uint cbSize;
        public Guid ClassGuid;
        public uint DevInst;
        public IntPtr Reserved;
    }

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool SetupDiGetINFClassW(string InfName, out Guid ClassGuid, System.Text.StringBuilder ClassName, int ClassNameSize, out int RequiredSize);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid ClassGuid, IntPtr hwndParent);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool SetupDiCreateDeviceInfoW(IntPtr DeviceInfoSet, string DeviceName, ref Guid ClassGuid, string DeviceDescription, IntPtr hwndParent, uint CreationFlags, ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool SetupDiSetDeviceRegistryPropertyW(IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData, uint Property, byte[] PropertyBuffer, int PropertyBufferSize);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool SetupDiCallClassInstaller(uint InstallFunction, IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", SetLastError = true)]
    private static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);

    public static bool InstallRootDevice(string infPath, string hardwareId) {
        Guid classGuid = Guid.Empty;
        var className = new System.Text.StringBuilder(128);
        int req = 0;
        if (!SetupDiGetINFClassW(infPath, out classGuid, className, className.Capacity, out req)) {
            return false;
        }
        IntPtr devInfoSet = SetupDiCreateDeviceInfoList(ref classGuid, IntPtr.Zero);
        if (devInfoSet == new IntPtr(-1)) {
            return false;
        }
        try {
            var devData = new SP_DEVINFO_DATA();
            devData.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
            if (!SetupDiCreateDeviceInfoW(devInfoSet, className.ToString(), ref classGuid, null, IntPtr.Zero, DICD_GENERATE_ID, ref devData)) {
                return false;
            }
            byte[] hwidBytes = System.Text.Encoding.Unicode.GetBytes(hardwareId + "\0\0");
            if (!SetupDiSetDeviceRegistryPropertyW(devInfoSet, ref devData, SPDRP_HARDWAREID, hwidBytes, hwidBytes.Length)) {
                return false;
            }
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, devInfoSet, ref devData)) {
                return false;
            }
            bool reboot = false;
            return UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hardwareId, infPath, INSTALLFLAG_FORCE, out reboot);
        } finally {
            SetupDiDestroyDeviceInfoList(devInfoSet);
        }
    }
}
"@
    return [ScamMixerDevNodeHelper]::InstallRootDevice($InfPath, $HardwareId)
}

$existing = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object {
    $_.InstanceId -like "ROOT\USBIP_WIN2\UDE*" -or
    $_.InstanceId -like "ROOT\USB\*" -and $_.FriendlyName -like "*USBip*"
}

if (-not $existing) {
    $created = $false
    if (Test-Path $devnodeExe) {
        Write-Host "Creating root-enumerated USBIP virtual host controller via devnode.exe..."
        $devProc = Start-Process -FilePath $devnodeExe `
            -ArgumentList @("install", "`"$udeInf`"", "`"ROOT\USBIP_WIN2\UDE`"") `
            -WorkingDirectory $DriverDir `
            -Wait -PassThru -NoNewWindow
        if ($devProc.ExitCode -eq 0 -or $devProc.ExitCode -eq 3010) {
            $created = $true
        } else {
            Write-Warning "devnode.exe returned $($devProc.ExitCode); trying SetupAPI fallback..."
        }
    }

    if (-not $created) {
        $created = Install-RootNodeSetupApi -InfPath $udeInf -HardwareId "ROOT\USBIP_WIN2\UDE"
        if (-not $created) {
            throw "Failed to create virtual host controller device node ROOT\USBIP_WIN2\UDE"
        }
    }
}

# Rescan PnP tree and re-apply Extension INF onto USB\ROOT_HUB30 child created by usbip2_ude
Invoke-PnpUtil -Arguments @("/scan-devices") | Out-Null
Start-Sleep -Milliseconds 500
Invoke-PnpUtil -Arguments @("/add-driver", "`"$filterInf`"", "/install") | Out-Null

$udeDevices = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object {
    $_.FriendlyName -like "*USBip*" -or $_.InstanceId -like "*USBIP_WIN2*"
}
foreach ($dev in $udeDevices) {
    if ($dev.Status -ne "OK") {
        Invoke-PnpUtil -Arguments @("/enable-device", "`"$($dev.InstanceId)`"") | Out-Null
    }
    Write-Host "PnP Device ready: $($dev.InstanceId) [$($dev.Status)] $($dev.FriendlyName)"
}

Write-Host "WHQL virtual USB audio host controller installed successfully."
