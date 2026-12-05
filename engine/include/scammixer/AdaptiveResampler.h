#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace scammixer {

// Zero-allocation real-time cubic Hermite resampler with optional PI clock-drift compensation.
// Used only when an endpoint runs at a different sample rate OR exhibits quartz drift relative
// to the master mixer clock. Pre-allocates all scratch memory in Configure().
class AdaptiveResampler {
public:
    void Configure(uint32_t sourceRate, uint32_t targetRate, size_t maxInputFrames = 4096);
    void Reset() noexcept;

    // Adjust resampling ratio slightly (+/- 0.25%) using ringbuffer fill error to prevent
    // underruns/overruns across asynchronous USB/onboard audio clocks.
    void UpdateDriftControl(double fillRatioError) noexcept;

    [[nodiscard]] bool IsBypass() const noexcept;
    [[nodiscard]] bool IsHistorySilent() const noexcept;
    void AdvanceSilent(size_t frames) noexcept;
    [[nodiscard]] size_t RequiredInputFrames(size_t outputFrames) const noexcept;

    // Resamples interleaved stereo float input into interleaved stereo float output.
    // Returns number of output frames written (never exceeds maxOutputFrames).
    size_t ProcessStereo(
        const float* inStereo,
        size_t inFrames,
        float* outStereo,
        size_t maxOutputFrames) noexcept;

    [[nodiscard]] double CurrentRatio() const noexcept { return baseRatio_ * driftFactor_; }

private:
    uint32_t srcRate_{48000};
    uint32_t dstRate_{48000};
    double baseRatio_{1.0};      // srcRate / dstRate
    double driftFactor_{1.0};
    double driftIntegral_{0.0};
    double smoothedFillError_{0.0};
    double phase_{0.0};

    // 4-frame history for cubic Hermite interpolation across block boundaries
    float histL_[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float histR_[4]{0.0f, 0.0f, 0.0f, 0.0f};
    std::vector<float> workBuffer_;
};

} // namespace scammixer
