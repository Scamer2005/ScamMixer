#pragma once

#include "scammixer/AudioBackend.h"
#include "scammixer/DeviceManager.h"
#include "scammixer/EngineApi.h"
#include "scammixer/MixerCore.h"
#include "scammixer/TelemetryShm.h"
#include "scammixer/Types.h"
#include "scammixer/VirtualAudioBridge.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace scammixer {

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Start(const SmEngineConfig& config);
    void Stop();
    bool ApplyConfig(const SmEngineConfig& config);

    void SetInputEnabled(uint32_t index, bool enabled) noexcept;
    void SetInputGainDb(uint32_t index, float gainDb) noexcept;
    void SetInputMute(uint32_t index, bool muted) noexcept;
    void SetInputSolo(uint32_t index, bool solo) noexcept;
    void SetInputRouting(uint32_t index, uint32_t outputIndex, bool enabled) noexcept;

    void SetOutputEnabled(uint32_t index, bool enabled) noexcept;
    void SetOutputGainDb(uint32_t index, float gainDb) noexcept;
    void SetOutputMute(uint32_t index, bool muted) noexcept;

    uint32_t GetDevices(SmDeviceInfo* outDevices, uint32_t maxCount);
    void RefreshDevices();
    [[nodiscard]] uint64_t GetDeviceChangeCounter() const noexcept;
    bool ReadTelemetry(SmTelemetrySnapshot& outSnapshot) const noexcept;

private:
    void OpenConfiguredStreams();
    void CloseAllStreams();
    void MixerThreadLoop();
    void WatchdogThreadLoop();
    void PublishTelemetry(double cpuLoadPercent) noexcept;

    std::unique_ptr<IAudioEndpointStream> CreateBackendStream(AudioBackendMode mode);

    mutable std::mutex lifecycleMutex_;
    SmEngineConfig config_{};
    DeviceManager deviceManager_;
    MixerCore mixer_;
    TelemetryShmPublisher telemetryPub_;
    VirtualAudioBridge virtualBridge_;

    std::array<std::unique_ptr<IAudioEndpointStream>, kTotalInputs> inputStreams_;
    std::array<std::unique_ptr<IAudioEndpointStream>, kTotalOutputs> outputStreams_;

    std::atomic<bool> running_{false};
    std::atomic<bool> reconnectRequested_{false};
    std::mutex watchdogMutex_;
    std::condition_variable watchdogCv_;
    std::thread mixerThread_;
    std::thread watchdogThread_;
    SmTelemetrySnapshot lastPublishedSnap_{};
    bool hasPublishedSnap_{false};
};

} // namespace scammixer
