#pragma once

#include <stdint.h>

#if defined(_WIN32)
  #ifdef SCAMMIXER_EXPORTS
    #define SCAMMIXER_API __declspec(dllexport)
  #else
    #define SCAMMIXER_API __declspec(dllimport)
  #endif
  #define SCAMMIXER_CALL __stdcall
#else
  #define SCAMMIXER_API __attribute__((visibility("default")))
  #define SCAMMIXER_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SCAMMIXER_C_MAX_INPUTS 4
#define SCAMMIXER_C_MAX_OUTPUTS 2
#define SCAMMIXER_C_DEVICE_ID_LEN 256
#define SCAMMIXER_C_DEVICE_NAME_LEN 128
#define SCAMMIXER_TELEMETRY_SHM_NAME L"Local\\ScamMixerTelemetry_v1"

#pragma pack(push, 8)

typedef struct SmDeviceInfo {
    wchar_t id[SCAMMIXER_C_DEVICE_ID_LEN];
    wchar_t name[SCAMMIXER_C_DEVICE_NAME_LEN];
    uint32_t direction;          // 0 = Capture, 1 = Render
    uint32_t backendMode;        // 0 = WasapiShared, 1 = WasapiExclusive, 2 = Asio
    uint32_t defaultSampleRate;
    uint32_t channels;
    uint32_t isDefault;
    uint32_t isVirtualScamMixer; // 1 if ScamMixer Input / ScamMixer Out virtual endpoint
} SmDeviceInfo;

typedef struct SmChannelTelemetry {
    float peakLeft;
    float peakRight;
    float rmsLeft;
    float rmsRight;
    uint32_t clipped;
    uint32_t connectionState;    // DeviceConnectionState
    uint32_t actualSampleRate;
    uint32_t actualChannels;
    uint32_t bufferFrames;
    uint32_t backendMode;
    double latencyMs;
} SmChannelTelemetry;

typedef struct SmTelemetrySnapshot {
    uint32_t version;            // = 1
    uint32_t reserved;
    uint64_t sequence;           // Odd during write, even when consistent
    uint32_t engineRunning;
    uint32_t masterSampleRate;
    uint32_t configuredBufferFrames;
    uint32_t latencyPreset;
    uint64_t xrunCount;
    double cpuLoadPercent;
    SmChannelTelemetry inputs[SCAMMIXER_C_MAX_INPUTS];
    SmChannelTelemetry outputs[SCAMMIXER_C_MAX_OUTPUTS];
} SmTelemetrySnapshot;

typedef struct SmInputConfig {
    wchar_t deviceId[SCAMMIXER_C_DEVICE_ID_LEN];
    uint32_t enabled;
    uint32_t muted;
    uint32_t solo;
    uint32_t backendMode;
    float gainDb;
    uint32_t routeToHw;
    uint32_t routeToVirtual;
} SmInputConfig;

typedef struct SmOutputConfig {
    wchar_t deviceId[SCAMMIXER_C_DEVICE_ID_LEN];
    uint32_t enabled;
    uint32_t muted;
    uint32_t backendMode;
    float gainDb;
} SmOutputConfig;

typedef struct SmEngineConfig {
    uint32_t sampleRate;
    uint32_t latencyPreset;      // LatencyPreset
    uint32_t customBufferFrames; // 0 = use preset
    uint32_t autoDetectDevices;
    SmInputConfig inputs[SCAMMIXER_C_MAX_INPUTS];
    SmOutputConfig outputs[SCAMMIXER_C_MAX_OUTPUTS];
} SmEngineConfig;

#pragma pack(pop)

typedef void* SmEngineHandle;

SCAMMIXER_API SmEngineHandle SCAMMIXER_CALL SmEngine_Create(void);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_Destroy(SmEngineHandle handle);

SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_Start(SmEngineHandle handle, const SmEngineConfig* config);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_Stop(SmEngineHandle handle);
SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_ApplyConfig(SmEngineHandle handle, const SmEngineConfig* config);

// Lock-free real-time parameter updates (safe to call at UI drag rates)
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputEnabled(SmEngineHandle handle, uint32_t index, uint32_t enabled);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputGainDb(SmEngineHandle handle, uint32_t index, float gainDb);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputMute(SmEngineHandle handle, uint32_t index, uint32_t muted);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputSolo(SmEngineHandle handle, uint32_t index, uint32_t solo);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputRouting(SmEngineHandle handle, uint32_t index, uint32_t outputIndex, uint32_t enabled);

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputEnabled(SmEngineHandle handle, uint32_t index, uint32_t enabled);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputGainDb(SmEngineHandle handle, uint32_t index, float gainDb);
SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputMute(SmEngineHandle handle, uint32_t index, uint32_t muted);

// Device enumeration (thread-safe snapshot)
SCAMMIXER_API uint32_t SCAMMIXER_CALL SmEngine_GetDevices(
    SmEngineHandle handle,
    SmDeviceInfo* outDevices,
    uint32_t maxCount);

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_RefreshDevices(SmEngineHandle handle);
SCAMMIXER_API uint64_t SCAMMIXER_CALL SmEngine_GetDeviceChangeCounter(SmEngineHandle handle);
SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_ReadTelemetry(SmEngineHandle handle, SmTelemetrySnapshot* outSnapshot);

#ifdef __cplusplus
}
#endif
