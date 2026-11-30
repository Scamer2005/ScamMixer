#pragma once

#include "scammixer/AdaptiveResampler.h"
#include "scammixer/AudioBackend.h"

#include <atomic>
#include <thread>
#include <vector>

namespace scammixer {

// Real-time WASAPI endpoint stream supporting Shared (IAudioClient3 low-latency),
// Exclusive (AUDCLNT_SHAREMODE_EXCLUSIVE), and Loopback capture for ScamMixer Input.
class WasapiEndpointStream final : public IAudioEndpointStream {
public:
    WasapiEndpointStream() = default;
    ~WasapiEndpointStream() override;

    bool Open(const EndpointOpenParams& params, MixerCore* mixer) override;
    bool Start() override;
    void Stop() override;
    void Close() override;

    [[nodiscard]] EndpointRuntimeInfo GetRuntimeInfo() const noexcept override;
    [[nodiscard]] bool NeedsReconnect() const noexcept override;

private:
    void WorkerLoop();

    EndpointOpenParams params_{};
    MixerCore* mixer_{nullptr};

    std::atomic<bool> running_{false};
    std::atomic<bool> needsReconnect_{false};
    std::atomic<DeviceConnectionState> state_{DeviceConnectionState::Unassigned};

    uint32_t deviceSampleRate_{48000};
    uint32_t deviceChannels_{2};
    uint32_t bufferFrames_{256};
    uint32_t bitsPerSample_{32};
    bool isFloat_{true};
    double latencyMs_{0.0};

    void* device_{nullptr};        // IMMDevice*
    void* audioClient_{nullptr};   // IAudioClient* / IAudioClient3*
    void* captureClient_{nullptr}; // IAudioCaptureClient*
    void* renderClient_{nullptr};  // IAudioRenderClient*
    void* sampleEvent_{nullptr};   // HANDLE
    void* stopEvent_{nullptr};     // HANDLE

    // Optional silent clock-driver render client for loopback endpoints when idle
    void* loopbackSilenceClient_{nullptr};

    AdaptiveResampler resampler_;
    std::vector<float> convertScratch_;
    std::vector<float> stereoScratch_;
    std::vector<float> resampledScratch_;
    std::thread worker_;
};

} // namespace scammixer
