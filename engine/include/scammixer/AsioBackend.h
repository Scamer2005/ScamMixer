#pragma once

#include "scammixer/AdaptiveResampler.h"
#include "scammixer/AudioBackend.h"

#include <atomic>
#include <vector>

namespace scammixer {

// Clean-room dynamic COM host for installed Windows ASIO drivers (HKLM\SOFTWARE\ASIO).
// Loads the driver DLL/COM server dynamically without shipping proprietary Steinberg binaries.
class AsioEndpointStream final : public IAudioEndpointStream {
public:
    AsioEndpointStream() = default;
    ~AsioEndpointStream() override;

    bool Open(const EndpointOpenParams& params, MixerCore* mixer) override;
    bool Start() override;
    void Stop() override;
    void Close() override;

    [[nodiscard]] EndpointRuntimeInfo GetRuntimeInfo() const noexcept override;
    [[nodiscard]] bool NeedsReconnect() const noexcept override;

    // Invoked from ASIO driver callback thread
    void OnBufferSwitch(long doubleBufferIndex) noexcept;
    void OnSampleRateChanged(double sRate) noexcept;
    void OnResetRequest() noexcept;

private:
    EndpointOpenParams params_{};
    MixerCore* mixer_{nullptr};

    void* asioDriver_{nullptr}; // IASIO*
    bool comOwned_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> needsReconnect_{false};
    std::atomic<DeviceConnectionState> state_{DeviceConnectionState::Unassigned};

    uint32_t sampleRate_{48000};
    uint32_t bufferFrames_{256};
    uint32_t channels_{2};
    long sampleType_{18}; // ASIOSTFloat32LSB = 18
    double latencyMs_{0.0};

    struct AsioChannelBuffer {
        long isInput{0};
        long channelNum{0};
        void* buffers[2]{nullptr, nullptr};
    };
    std::vector<AsioChannelBuffer> channelBuffers_;
    AdaptiveResampler resampler_;
    std::vector<float> stereoScratch_;
    std::vector<float> resampledScratch_;
};

} // namespace scammixer
