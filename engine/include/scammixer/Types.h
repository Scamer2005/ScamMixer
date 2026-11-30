#pragma once

#include <cstdint>

namespace scammixer {

constexpr uint32_t kMaxHwInputs = 3;
constexpr uint32_t kVirtualInputIndex = 3;
constexpr uint32_t kTotalInputs = 4;

constexpr uint32_t kHwOutputIndex = 0;
constexpr uint32_t kVirtualOutputIndex = 1;
constexpr uint32_t kTotalOutputs = 2;

constexpr uint32_t kStereoChannels = 2;
constexpr uint32_t kMaxBlockFrames = 4096;
constexpr uint32_t kTelemetryVersion = 1;

enum class LatencyPreset : uint32_t {
    UltraLow = 0, // Target 64-128 frames
    Low      = 1, // Target 128-256 frames
    Balanced = 2, // Target 256-512 frames
    Stable   = 3  // Target 512-1024 frames
};

enum class AudioBackendMode : uint32_t {
    WasapiShared    = 0,
    WasapiExclusive = 1,
    Asio            = 2
};

enum class DeviceConnectionState : uint32_t {
    Unassigned   = 0,
    Connected    = 1,
    Disconnected = 2,
    Reconnecting = 3,
    Error        = 4
};

enum class EndpointDirection : uint32_t {
    Capture = 0, // Audio input device
    Render  = 1  // Audio output device
};

inline uint32_t TargetFramesForPreset(LatencyPreset preset, uint32_t sampleRate) noexcept {
    // Scale gracefully for higher sample rates (e.g., 96k/192k) while keeping sub-10ms targets
    const uint32_t multiplier = (sampleRate >= 176400) ? 4 : (sampleRate >= 88200 ? 2 : 1);
    switch (preset) {
        case LatencyPreset::UltraLow: return 96 * multiplier;
        case LatencyPreset::Low:      return 192 * multiplier;
        case LatencyPreset::Balanced: return 384 * multiplier;
        case LatencyPreset::Stable:   return 768 * multiplier;
        default:                      return 384 * multiplier;
    }
}

} // namespace scammixer
