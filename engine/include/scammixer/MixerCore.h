#pragma once

#include "scammixer/DspUtils.h"
#include "scammixer/LockFreeRingBuffer.h"
#include "scammixer/Types.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace scammixer {

struct InputControlState {
    std::atomic<bool> enabled{false};
    std::atomic<bool> muted{false};
    std::atomic<bool> solo{false};
    std::atomic<float> gainDb{0.0f};
    std::array<std::atomic<bool>, kTotalOutputs> routeToOutput{};
};

struct OutputControlState {
    std::atomic<bool> enabled{true};
    std::atomic<bool> muted{false};
    std::atomic<float> gainDb{0.0f};
};

struct MixerTelemetryBlock {
    std::array<dsp::MeterStats, kTotalInputs> inputMeters{};
    std::array<dsp::MeterStats, kTotalOutputs> outputMeters{};
    std::atomic<uint64_t> xrunCount{0};
};

// Real-time zero-allocation 4-input -> 2-output stereo float32 mixer core.
// Runs on a single dedicated real-time mixer thread (or test harness).
class MixerCore {
public:
    MixerCore();

    void Configure(uint32_t sampleRate, uint32_t blockFrames);
    void ResetBuffers() noexcept;
    void PrefillOutputSilence() noexcept;
    void SetInputStartupPrimeFrames(size_t primeFrames) noexcept;

    // Input producers call PushInputFrames from their capture threads
    size_t PushInputFrames(uint32_t inputIndex, const float* interleavedStereo, size_t frames) noexcept;

    // Output consumers call PopOutputFrames from their render threads
    size_t PopOutputFrames(uint32_t outputIndex, float* outInterleavedStereo, size_t frames) noexcept;

    [[nodiscard]] size_t InputAvailableFrames(uint32_t inputIndex) const noexcept;
    [[nodiscard]] size_t OutputAvailableFrames(uint32_t outputIndex) const noexcept;
    [[nodiscard]] size_t OutputWritableFrames(uint32_t outputIndex) const noexcept;

    // Lock-free parameter setters (UI thread safe)
    void SetInputEnabled(uint32_t index, bool enabled) noexcept;
    void SetInputGainDb(uint32_t index, float gainDb) noexcept;
    void SetInputMute(uint32_t index, bool muted) noexcept;
    void SetInputSolo(uint32_t index, bool solo) noexcept;
    void SetInputRouting(uint32_t index, uint32_t outputIndex, bool enabled) noexcept;

    void SetOutputEnabled(uint32_t index, bool enabled) noexcept;
    void SetOutputGainDb(uint32_t index, float gainDb) noexcept;
    void SetOutputMute(uint32_t index, bool muted) noexcept;

    // Executes one real-time mix cycle of `frames` (<= configured max block frames).
    // Strictly zero heap allocations, zero locks, zero blocking.
    void ProcessBlock(size_t frames) noexcept;

    [[nodiscard]] const MixerTelemetryBlock& Telemetry() const noexcept { return telemetry_; }
    [[nodiscard]] uint32_t SampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] uint32_t BlockFrames() const noexcept { return blockFrames_; }

    // Exposes smoothed target fill level in frames for drift compensation
    [[nodiscard]] size_t TargetRingBufferFillFrames() const noexcept { return targetFillFrames_; }

private:
    uint32_t sampleRate_{48000};
    uint32_t blockFrames_{256};
    size_t targetFillFrames_{512};
    size_t inputPrimeFrames_{0};

    std::array<LockFreeRingBuffer, kTotalInputs> inputRings_;
    std::array<LockFreeRingBuffer, kTotalOutputs> outputRings_;
    std::array<bool, kTotalInputs> inputPrimed_{};
    std::array<uint32_t, kTotalInputs> inputPrimeWaitBlocks_{};

    std::array<InputControlState, kTotalInputs> inputControls_;
    std::array<OutputControlState, kTotalOutputs> outputControls_;

    std::array<dsp::GainSmoother, kTotalInputs> inputSmoothers_;
    std::array<std::array<dsp::GainSmoother, kTotalInputs>, kTotalOutputs> sendSmoothers_;
    std::array<dsp::GainSmoother, kTotalOutputs> outputSmoothers_;

    // Pre-allocated scratch buffers (never resized on audio thread)
    std::vector<float> channelScratch_;
    std::array<std::vector<float>, kTotalOutputs> mixBuses_;
    std::vector<float> outScratch_;

    MixerTelemetryBlock telemetry_;
};

} // namespace scammixer
