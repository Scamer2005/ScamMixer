#include "scammixer/AdaptiveResampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace scammixer {

namespace {

inline float CubicHermite(float y0, float y1, float y2, float y3, float t) noexcept {
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

void AdaptiveResampler::Configure(uint32_t sourceRate, uint32_t targetRate, size_t maxInputFrames) {
    srcRate_ = std::max<uint32_t>(8000, sourceRate);
    dstRate_ = std::max<uint32_t>(8000, targetRate);
    baseRatio_ = static_cast<double>(srcRate_) / static_cast<double>(dstRate_);
    workBuffer_.assign((4 + std::max<size_t>(maxInputFrames, 4096)) * 2, 0.0f);
    Reset();
}

void AdaptiveResampler::Reset() noexcept {
    driftFactor_ = 1.0;
    driftIntegral_ = 0.0;
    phase_ = 0.0;
    std::memset(histL_, 0, sizeof(histL_));
    std::memset(histR_, 0, sizeof(histR_));
}

void AdaptiveResampler::UpdateDriftControl(double fillRatioError) noexcept {
    // PI controller keeps ringbuffer near target fill without audible pitch wobble.
    // fillRatioError > 0 means buffer is fuller than target -> consume slightly faster (increase step).
    const double clampedError = std::clamp(fillRatioError, -0.5, 0.5);
    constexpr double kKp = 0.0008;
    constexpr double kKi = 0.00002;
    driftIntegral_ = std::clamp(driftIntegral_ + clampedError, -10.0, 10.0);
    const double delta = kKp * clampedError + kKi * driftIntegral_;
    driftFactor_ = std::clamp(1.0 + delta, 0.9975, 1.0025);
}

bool AdaptiveResampler::IsBypass() const noexcept {
    return (srcRate_ == dstRate_) && (std::abs(driftFactor_ - 1.0) < 1.0e-6);
}

size_t AdaptiveResampler::ProcessStereo(
    const float* inStereo,
    size_t inFrames,
    float* outStereo,
    size_t maxOutputFrames) noexcept {
    if (inStereo == nullptr || outStereo == nullptr || inFrames == 0 || maxOutputFrames == 0) {
        return 0;
    }

    if (IsBypass()) {
        const size_t copyFrames = std::min(inFrames, maxOutputFrames);
        std::memcpy(outStereo, inStereo, copyFrames * 2 * sizeof(float));
        return copyFrames;
    }

    // Clamp to pre-allocated capacity to guarantee zero heap allocation on audio thread
    const size_t maxWorkFrames = (workBuffer_.size() / 2) - 4;
    const size_t frames = std::min(inFrames, maxWorkFrames);
    if (frames == 0) {
        return 0;
    }

    for (size_t i = 0; i < 4; ++i) {
        workBuffer_[i * 2] = histL_[i];
        workBuffer_[i * 2 + 1] = histR_[i];
    }
    std::memcpy(workBuffer_.data() + 8, inStereo, frames * 2 * sizeof(float));

    const double step = baseRatio_ * driftFactor_;
    size_t outCount = 0;

    while (phase_ < static_cast<double>(frames) && outCount < maxOutputFrames) {
        const double clampedPhase = std::max(0.0, phase_);
        const size_t idx = static_cast<size_t>(clampedPhase);
        if (idx >= frames) {
            break;
        }
        const float frac = static_cast<float>(clampedPhase - static_cast<double>(idx));

        // 2-frame lookbehind alignment ensures indices k-1..k+2 stay strictly within [1, 3 + frames]
        const size_t k = 2 + idx;
        const float l0 = workBuffer_[(k - 1) * 2];
        const float l1 = workBuffer_[k * 2];
        const float l2 = workBuffer_[(k + 1) * 2];
        const float l3 = workBuffer_[(k + 2) * 2];

        const float r0 = workBuffer_[(k - 1) * 2 + 1];
        const float r1 = workBuffer_[k * 2 + 1];
        const float r2 = workBuffer_[(k + 1) * 2 + 1];
        const float r3 = workBuffer_[(k + 2) * 2 + 1];

        outStereo[outCount * 2] = CubicHermite(l0, l1, l2, l3, frac);
        outStereo[outCount * 2 + 1] = CubicHermite(r0, r1, r2, r3, frac);

        ++outCount;
        phase_ += step;
    }

    phase_ -= static_cast<double>(frames);

    // Save tail 4 frames for next block continuity
    for (size_t i = 0; i < 4; ++i) {
        const size_t srcIdx = frames + i;
        histL_[i] = workBuffer_[srcIdx * 2];
        histR_[i] = workBuffer_[srcIdx * 2 + 1];
    }

    return outCount;
}

} // namespace scammixer
