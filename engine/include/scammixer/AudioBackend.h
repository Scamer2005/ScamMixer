#pragma once

#include "scammixer/Types.h"

#include <cstdint>
#include <string>

namespace scammixer {

class MixerCore;

struct EndpointOpenParams {
    std::wstring deviceId;
    EndpointDirection direction{EndpointDirection::Capture};
    AudioBackendMode mode{AudioBackendMode::WasapiShared};
    uint32_t targetSampleRate{48000};
    uint32_t targetBufferFrames{256};
    uint32_t channelSlot{0}; // 0..3 for input, 0..1 for output
    bool isLoopbackCapture{false};
};

struct EndpointRuntimeInfo {
    DeviceConnectionState state{DeviceConnectionState::Unassigned};
    uint32_t actualSampleRate{0};
    uint32_t actualChannels{0};
    uint32_t bufferFrames{0};
    double latencyMs{0.0};
};

class IAudioEndpointStream {
public:
    virtual ~IAudioEndpointStream() = default;

    virtual bool Open(const EndpointOpenParams& params, MixerCore* mixer) = 0;
    virtual bool Start() = 0;
    virtual void Stop() = 0;
    virtual void Close() = 0;

    [[nodiscard]] virtual EndpointRuntimeInfo GetRuntimeInfo() const noexcept = 0;
    [[nodiscard]] virtual bool NeedsReconnect() const noexcept = 0;
};

} // namespace scammixer
