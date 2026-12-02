#include "scammixer/EngineApi.h"
#include "scammixer/AudioEngine.h"

namespace {

scammixer::AudioEngine* AsEngine(SmEngineHandle handle) noexcept {
    return static_cast<scammixer::AudioEngine*>(handle);
}

} // namespace

extern "C" {

SCAMMIXER_API SmEngineHandle SCAMMIXER_CALL SmEngine_Create(void) {
    return new scammixer::AudioEngine();
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_Destroy(SmEngineHandle handle) {
    delete AsEngine(handle);
}

SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_Start(SmEngineHandle handle, const SmEngineConfig* config) {
    auto* eng = AsEngine(handle);
    if (!eng || !config) return 0;
    return eng->Start(*config) ? 1 : 0;
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_Stop(SmEngineHandle handle) {
    if (auto* eng = AsEngine(handle)) {
        eng->Stop();
    }
}

SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_ApplyConfig(SmEngineHandle handle, const SmEngineConfig* config) {
    auto* eng = AsEngine(handle);
    if (!eng || !config) return 0;
    return eng->ApplyConfig(*config) ? 1 : 0;
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputEnabled(SmEngineHandle handle, uint32_t index, uint32_t enabled) {
    if (auto* eng = AsEngine(handle)) eng->SetInputEnabled(index, enabled != 0);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputGainDb(SmEngineHandle handle, uint32_t index, float gainDb) {
    if (auto* eng = AsEngine(handle)) eng->SetInputGainDb(index, gainDb);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputMute(SmEngineHandle handle, uint32_t index, uint32_t muted) {
    if (auto* eng = AsEngine(handle)) eng->SetInputMute(index, muted != 0);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputSolo(SmEngineHandle handle, uint32_t index, uint32_t solo) {
    if (auto* eng = AsEngine(handle)) eng->SetInputSolo(index, solo != 0);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetInputRouting(SmEngineHandle handle, uint32_t index, uint32_t outputIndex, uint32_t enabled) {
    if (auto* eng = AsEngine(handle)) eng->SetInputRouting(index, outputIndex, enabled != 0);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputEnabled(SmEngineHandle handle, uint32_t index, uint32_t enabled) {
    if (auto* eng = AsEngine(handle)) eng->SetOutputEnabled(index, enabled != 0);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputGainDb(SmEngineHandle handle, uint32_t index, float gainDb) {
    if (auto* eng = AsEngine(handle)) eng->SetOutputGainDb(index, gainDb);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_SetOutputMute(SmEngineHandle handle, uint32_t index, uint32_t muted) {
    if (auto* eng = AsEngine(handle)) eng->SetOutputMute(index, muted != 0);
}

SCAMMIXER_API uint32_t SCAMMIXER_CALL SmEngine_GetDevices(
    SmEngineHandle handle,
    SmDeviceInfo* outDevices,
    uint32_t maxCount) {
    auto* eng = AsEngine(handle);
    if (!eng || !outDevices || maxCount == 0) return 0;
    return eng->GetDevices(outDevices, maxCount);
}

SCAMMIXER_API void SCAMMIXER_CALL SmEngine_RefreshDevices(SmEngineHandle handle) {
    if (auto* eng = AsEngine(handle)) eng->RefreshDevices();
}

SCAMMIXER_API uint64_t SCAMMIXER_CALL SmEngine_GetDeviceChangeCounter(SmEngineHandle handle) {
    auto* eng = AsEngine(handle);
    return eng ? eng->GetDeviceChangeCounter() : 0;
}

SCAMMIXER_API int32_t SCAMMIXER_CALL SmEngine_ReadTelemetry(SmEngineHandle handle, SmTelemetrySnapshot* outSnapshot) {
    auto* eng = AsEngine(handle);
    if (!eng || !outSnapshot) return 0;
    return eng->ReadTelemetry(*outSnapshot) ? 1 : 0;
}

} // extern "C"
