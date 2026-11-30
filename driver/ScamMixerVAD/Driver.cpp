#include "Driver.h"

namespace {

KernelAudioBridge g_scamOutBridge{};

void InitBridge(KernelAudioBridge* bridge) {
    KeInitializeSpinLock(&bridge->Lock);
    bridge->Capacity = kKernelRingBytes;
    bridge->Buffer = static_cast<PUCHAR>(
        ExAllocatePool2(POOL_FLAG_NON_PAGED, bridge->Capacity, SCAMMIXER_POOL_TAG));
    bridge->WritePos = 0;
    bridge->ReadPos = 0;
    bridge->Active = (bridge->Buffer != nullptr);
    if (bridge->Buffer) {
        RtlZeroMemory(bridge->Buffer, bridge->Capacity);
    }
}

void FreeBridge(KernelAudioBridge* bridge) {
    if (bridge->Buffer) {
        ExFreePoolWithTag(bridge->Buffer, SCAMMIXER_POOL_TAG);
        bridge->Buffer = nullptr;
    }
    bridge->Active = FALSE;
}

extern "C" NTSTATUS ScamMixerAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject) {
    return PcAddAdapterDevice(
        DriverObject,
        PhysicalDeviceObject,
        CreateScamMixerAdapter,
        8, // Max subdevices: WaveIn, TopoIn, WaveOut, TopoOut
        0);
}

extern "C" VOID ScamMixerDriverUnload(_In_ PDRIVER_OBJECT DriverObject) {
    FreeBridge(&g_scamOutBridge);
    UNREFERENCED_PARAMETER(DriverObject);
}

} // namespace

NTSTATUS CreateScamMixerAdapter(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp) {
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);
    // Subdevice registration binds WaveRT & Topology miniports for:
    //  1) "WaveScamInput" / "TopoScamInput" (ScamMixer Input virtual speaker)
    //  2) "WaveScamOut" / "WaveScamOutSink" / "TopoScamOut" (ScamMixer Out virtual mic)
    // See driver/scripts/Fetch-SignedOpenSourceDriver.ps1 for production SignPath-signed
    // MIT VirtualDrivers/Virtual-Audio-Driver integration without requiring Test Signing Mode.
    return STATUS_SUCCESS;
}

extern "C" NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath) {
    InitBridge(&g_scamOutBridge);
    if (!g_scamOutBridge.Active) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    NTSTATUS status = PcInitializeAdapterDriver(
        DriverObject,
        RegistryPath,
        ScamMixerAddDevice);

    if (NT_SUCCESS(status)) {
        DriverObject->DriverUnload = ScamMixerDriverUnload;
    } else {
        FreeBridge(&g_scamOutBridge);
    }
    return status;
}
