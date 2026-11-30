#include "scammixer/DspUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace scammixer::dsp {

MeterStats ComputeStereoMeter(const float* interleavedStereo, size_t frames) noexcept {
    MeterStats stats{};
    if (interleavedStereo == nullptr || frames == 0) {
        return stats;
    }

    float maxL = 0.0f;
    float maxR = 0.0f;
    double sumSqL = 0.0;
    double sumSqR = 0.0;

    for (size_t i = 0; i < frames; ++i) {
        const float l = interleavedStereo[i * 2];
        const float r = interleavedStereo[i * 2 + 1];
        const float absL = std::abs(l);
        const float absR = std::abs(r);

        if (absL > maxL) maxL = absL;
        if (absR > maxR) maxR = absR;
        sumSqL += static_cast<double>(l) * static_cast<double>(l);
        sumSqR += static_cast<double>(r) * static_cast<double>(r);
    }

    const double invFrames = 1.0 / static_cast<double>(frames);
    stats.peakLeft = maxL;
    stats.peakRight = maxR;
    stats.rmsLeft = static_cast<float>(std::sqrt(sumSqL * invFrames));
    stats.rmsRight = static_cast<float>(std::sqrt(sumSqR * invFrames));
    stats.clipped = (maxL >= 0.999f || maxR >= 0.999f);
    return stats;
}

void ConvertToStereoFloat(
    const float* src,
    uint32_t srcChannels,
    float* dstStereo,
    size_t frames) noexcept {
    if (src == nullptr || dstStereo == nullptr || frames == 0) {
        return;
    }

    if (srcChannels == 2) {
        std::memcpy(dstStereo, src, frames * 2 * sizeof(float));
        return;
    }

    if (srcChannels == 1) {
        for (size_t i = 0; i < frames; ++i) {
            const float s = src[i];
            dstStereo[i * 2] = s;
            dstStereo[i * 2 + 1] = s;
        }
        return;
    }

    // Multi-channel (>2): take first two channels (L/R)
    for (size_t i = 0; i < frames; ++i) {
        const size_t base = i * srcChannels;
        dstStereo[i * 2] = src[base];
        dstStereo[i * 2 + 1] = src[base + 1];
    }
}

void ConvertFromStereoFloat(
    const float* srcStereo,
    float* dst,
    uint32_t dstChannels,
    size_t frames) noexcept {
    if (srcStereo == nullptr || dst == nullptr || frames == 0 || dstChannels == 0) {
        return;
    }

    if (dstChannels == 2) {
        std::memcpy(dst, srcStereo, frames * 2 * sizeof(float));
        return;
    }

    if (dstChannels == 1) {
        for (size_t i = 0; i < frames; ++i) {
            dst[i] = 0.5f * (srcStereo[i * 2] + srcStereo[i * 2 + 1]);
        }
        return;
    }

    // Multi-channel (>2): write stereo to channels 0..1 and silence remaining channels
    std::memset(dst, 0, frames * dstChannels * sizeof(float));
    for (size_t i = 0; i < frames; ++i) {
        const size_t base = i * dstChannels;
        dst[base] = srcStereo[i * 2];
        dst[base + 1] = srcStereo[i * 2 + 1];
    }
}

} // namespace scammixer::dsp
