#pragma once

#include <ntddk.h>
#include <portcls.h>
#include <stdunk.h>
#include <ksmedia.h>

// Pool tag 'SmVA'
#define SCAMMIXER_POOL_TAG 'AVmS'

// 256 KB lock-free kernel ringbuffer for ScamMixer Out Sink -> ScamMixer Out Capture
constexpr ULONG kKernelRingBytes = 262144;

struct KernelAudioBridge {
    KSPIN_LOCK Lock;
    PUCHAR Buffer;
    ULONG Capacity;
    ULONG WritePos;
    ULONG ReadPos;
    BOOLEAN Active;
};

NTSTATUS CreateScamMixerAdapter(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp);
