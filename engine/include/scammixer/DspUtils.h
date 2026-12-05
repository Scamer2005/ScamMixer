#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE2__)
  #include <xmmintrin.h>
#endif
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE3__)
  #include <pmmintrin.h>
#endif

namespace scammixer::dsp {

inline void EnableAudioThreadDenormalFlush() noexcept {
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE2__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
#endif
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE3__)
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
}

constexpr float kMinDb = -60.0f;
constexpr float kMaxDb = 12.0f;
constexpr float kSilenceThresholdDb = -59.9f;

inline float DbToLinear(float db) noexcept {
    if (db <= kSilenceThresholdDb) {
        return 0.0f;
    }
    const float clamped = std::clamp(db, kMinDb, kMaxDb);
    return std::pow(10.0f, clamped / 20.0f);
}

inline float LinearToDb(float linear) noexcept {
    if (linear <= 1.0e-6f) {
        return -120.0f;
    }
    return 20.0f * std::log10(linear);
}

// Smooth 1-pole exponential gain ramp to avoid zipper noise on fader/mute transitions
class GainSmoother {
public:
    void Configure(uint32_t sampleRate, float smoothingMs = 5.0f) noexcept {
        if (sampleRate == 0 || smoothingMs <= 0.0f) {
            coeff_ = 1.0f;
            return;
        }
        const float samples = (smoothingMs * 0.001f) * static_cast<float>(sampleRate);
        coeff_ = 1.0f - std::exp(-1.0f / std::max(samples, 1.0f));
    }

    void Snap(float targetLinear) noexcept {
        current_ = targetLinear;
        target_ = targetLinear;
    }

    void SetTarget(float targetLinear) noexcept {
        target_ = targetLinear;
    }

    [[nodiscard]] float Next() noexcept {
        current_ += (target_ - current_) * coeff_;
        // Flush denormals to zero
        if (std::abs(target_ - current_) < 1.0e-7f) {
            current_ = target_;
        }
        return current_;
    }

    void AdvanceSilent(size_t steps) noexcept {
        if (current_ == target_ || steps == 0) {
            return;
        }
        const float factor = std::pow(1.0f - coeff_, static_cast<float>(steps));
        current_ = target_ + (current_ - target_) * factor;
        if (std::abs(target_ - current_) < 1.0e-7f) {
            current_ = target_;
        }
    }

    [[nodiscard]] bool IsSettled() const noexcept { return current_ == target_; }
    [[nodiscard]] float Current() const noexcept { return current_; }

private:
    float current_{1.0f};
    float target_{1.0f};
    float coeff_{0.01f};
};

// Soft-limiting protection above -0.7 dBFS to prevent harsh digital wrap-around clipping
inline float SoftLimit(float sample) noexcept {
    const float absVal = std::abs(sample);
    if (absVal <= 0.92f) {
        return sample;
    }
    const float sign = (sample >= 0.0f) ? 1.0f : -1.0f;
    const float excess = absVal - 0.92f;
    const float compressed = 0.92f + 0.08f * std::tanh(excess / 0.08f);
    return sign * std::min(compressed, 1.0f);
}

struct MeterStats {
    float peakLeft{0.0f};
    float peakRight{0.0f};
    float rmsLeft{0.0f};
    float rmsRight{0.0f};
    bool clipped{false};
};

MeterStats ComputeStereoMeter(const float* interleavedStereo, size_t frames) noexcept;

// Convert arbitrary channel counts (1=mono, 2=stereo, >2=multi-ch) into interleaved stereo float32
void ConvertToStereoFloat(
    const float* src,
    uint32_t srcChannels,
    float* dstStereo,
    size_t frames) noexcept;

// Convert interleaved stereo float32 to arbitrary output channel count (1, 2, or N channels)
void ConvertFromStereoFloat(
    const float* srcStereo,
    float* dst,
    uint32_t dstChannels,
    size_t frames) noexcept;

// Vectorized (SSE2) DSP hot-path primitives
[[nodiscard]] bool IsBufferSilent(const float* src, size_t samples) noexcept;
void MultiplyBuffer(float* dst, float gain, size_t samples) noexcept;
void AccumulateBuffer(float* dst, const float* src, size_t samples) noexcept;
void AccumulateScaledBuffer(float* dst, const float* src, float gain, size_t samples) noexcept;
void SoftLimitCopy(float* dst, const float* src, size_t samples) noexcept;
void SoftLimitScaledCopy(float* dst, const float* src, float gain, size_t samples) noexcept;
void DecodeInt16ToFloat(const int16_t* src, float* dst, size_t samples, float gain = 1.0f) noexcept;
void EncodeFloatToInt16(const float* src, int16_t* dst, size_t samples, float gain = 1.0f) noexcept;

} // namespace scammixer::dsp
