#include "scammixer/DspUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE2__)
  #define SCAMMIXER_HAS_SSE2 1
  #include <emmintrin.h>
#else
  #define SCAMMIXER_HAS_SSE2 0
#endif

namespace scammixer::dsp {

MeterStats ComputeStereoMeter(const float* interleavedStereo, size_t frames) noexcept {
    MeterStats stats{};
    if (interleavedStereo == nullptr || frames == 0) {
        return stats;
    }

    float maxL = 0.0f;
    float maxR = 0.0f;
    float sumSqL = 0.0f;
    float sumSqR = 0.0f;
    size_t i = 0;

#if SCAMMIXER_HAS_SSE2
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    __m128 vMax = _mm_setzero_ps();
    __m128 vSumSq = _mm_setzero_ps();

    for (; i + 1 < frames; i += 2) {
        const __m128 v = _mm_loadu_ps(interleavedStereo + i * 2);
        const __m128 vAbs = _mm_and_ps(v, absMask);
        vMax = _mm_max_ps(vMax, vAbs);
        vSumSq = _mm_add_ps(vSumSq, _mm_mul_ps(v, v));
    }

    alignas(16) float maxArr[4]{};
    alignas(16) float sqArr[4]{};
    _mm_store_ps(maxArr, vMax);
    _mm_store_ps(sqArr, vSumSq);

    maxL = std::max(maxArr[0], maxArr[2]);
    maxR = std::max(maxArr[1], maxArr[3]);
    sumSqL = sqArr[0] + sqArr[2];
    sumSqR = sqArr[1] + sqArr[3];
#endif

    for (; i < frames; ++i) {
        const float l = interleavedStereo[i * 2];
        const float r = interleavedStereo[i * 2 + 1];
        const float absL = std::abs(l);
        const float absR = std::abs(r);

        if (absL > maxL) maxL = absL;
        if (absR > maxR) maxR = absR;
        sumSqL += l * l;
        sumSqR += r * r;
    }

    stats.peakLeft = maxL;
    stats.peakRight = maxR;
    if (maxL > 0.0f || maxR > 0.0f) {
        const float invFrames = 1.0f / static_cast<float>(frames);
        stats.rmsLeft = std::sqrt(sumSqL * invFrames);
        stats.rmsRight = std::sqrt(sumSqR * invFrames);
        stats.clipped = (maxL >= 0.999f || maxR >= 0.999f);
    }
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
        size_t i = 0;
#if SCAMMIXER_HAS_SSE2
        for (; i + 3 < frames; i += 4) {
            const __m128 m = _mm_loadu_ps(src + i);
            const __m128 lo = _mm_unpacklo_ps(m, m);
            const __m128 hi = _mm_unpackhi_ps(m, m);
            _mm_storeu_ps(dstStereo + i * 2, lo);
            _mm_storeu_ps(dstStereo + i * 2 + 4, hi);
        }
#endif
        for (; i < frames; ++i) {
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

bool IsBufferSilent(const float* src, size_t samples) noexcept {
    if (!src || samples == 0) {
        return true;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const __m128 vZero = _mm_setzero_ps();
    __m128 vAcc = _mm_setzero_ps();
    for (; i + 7 < samples; i += 8) {
        const __m128 a = _mm_loadu_ps(src + i);
        const __m128 b = _mm_loadu_ps(src + i + 4);
        vAcc = _mm_or_ps(vAcc, _mm_or_ps(a, b));
    }
    for (; i + 3 < samples; i += 4) {
        vAcc = _mm_or_ps(vAcc, _mm_loadu_ps(src + i));
    }
    vAcc = _mm_and_ps(vAcc, absMask);
    if (_mm_movemask_ps(_mm_cmpgt_ps(vAcc, vZero)) != 0) {
        return false;
    }
#endif
    for (; i < samples; ++i) {
        if (src[i] != 0.0f) {
            return false;
        }
    }
    return true;
}

void MultiplyBuffer(float* dst, float gain, size_t samples) noexcept {
    if (!dst || samples == 0 || gain == 1.0f) {
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 vGain = _mm_set1_ps(gain);
    for (; i + 7 < samples; i += 8) {
        const __m128 a = _mm_mul_ps(_mm_loadu_ps(dst + i), vGain);
        const __m128 b = _mm_mul_ps(_mm_loadu_ps(dst + i + 4), vGain);
        _mm_storeu_ps(dst + i, a);
        _mm_storeu_ps(dst + i + 4, b);
    }
    for (; i + 3 < samples; i += 4) {
        _mm_storeu_ps(dst + i, _mm_mul_ps(_mm_loadu_ps(dst + i), vGain));
    }
#endif
    for (; i < samples; ++i) {
        dst[i] *= gain;
    }
}

void AccumulateBuffer(float* dst, const float* src, size_t samples) noexcept {
    if (!dst || !src || samples == 0) {
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    for (; i + 7 < samples; i += 8) {
        const __m128 a = _mm_add_ps(_mm_loadu_ps(dst + i), _mm_loadu_ps(src + i));
        const __m128 b = _mm_add_ps(_mm_loadu_ps(dst + i + 4), _mm_loadu_ps(src + i + 4));
        _mm_storeu_ps(dst + i, a);
        _mm_storeu_ps(dst + i + 4, b);
    }
    for (; i + 3 < samples; i += 4) {
        _mm_storeu_ps(dst + i, _mm_add_ps(_mm_loadu_ps(dst + i), _mm_loadu_ps(src + i)));
    }
#endif
    for (; i < samples; ++i) {
        dst[i] += src[i];
    }
}

void AccumulateScaledBuffer(float* dst, const float* src, float gain, size_t samples) noexcept {
    if (!dst || !src || samples == 0 || gain == 0.0f) {
        return;
    }
    if (gain == 1.0f) {
        AccumulateBuffer(dst, src, samples);
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 vGain = _mm_set1_ps(gain);
    for (; i + 7 < samples; i += 8) {
        const __m128 s0 = _mm_mul_ps(_mm_loadu_ps(src + i), vGain);
        const __m128 s1 = _mm_mul_ps(_mm_loadu_ps(src + i + 4), vGain);
        _mm_storeu_ps(dst + i, _mm_add_ps(_mm_loadu_ps(dst + i), s0));
        _mm_storeu_ps(dst + i + 4, _mm_add_ps(_mm_loadu_ps(dst + i + 4), s1));
    }
    for (; i + 3 < samples; i += 4) {
        const __m128 s = _mm_mul_ps(_mm_loadu_ps(src + i), vGain);
        _mm_storeu_ps(dst + i, _mm_add_ps(_mm_loadu_ps(dst + i), s));
    }
#endif
    for (; i < samples; ++i) {
        dst[i] += src[i] * gain;
    }
}

void SoftLimitCopy(float* dst, const float* src, size_t samples) noexcept {
    if (!dst || !src || samples == 0) {
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const __m128 vThresh = _mm_set1_ps(0.92f);
    for (; i + 3 < samples; i += 4) {
        const __m128 v = _mm_loadu_ps(src + i);
        const __m128 vAbs = _mm_and_ps(v, absMask);
        if (_mm_movemask_ps(_mm_cmpgt_ps(vAbs, vThresh)) == 0) {
            _mm_storeu_ps(dst + i, v);
        } else {
            dst[i + 0] = SoftLimit(src[i + 0]);
            dst[i + 1] = SoftLimit(src[i + 1]);
            dst[i + 2] = SoftLimit(src[i + 2]);
            dst[i + 3] = SoftLimit(src[i + 3]);
        }
    }
#endif
    for (; i < samples; ++i) {
        dst[i] = SoftLimit(src[i]);
    }
}

void SoftLimitScaledCopy(float* dst, const float* src, float gain, size_t samples) noexcept {
    if (!dst || !src || samples == 0) {
        return;
    }
    if (gain == 1.0f) {
        SoftLimitCopy(dst, src, samples);
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const __m128 vThresh = _mm_set1_ps(0.92f);
    const __m128 vGain = _mm_set1_ps(gain);
    for (; i + 3 < samples; i += 4) {
        const __m128 v = _mm_mul_ps(_mm_loadu_ps(src + i), vGain);
        const __m128 vAbs = _mm_and_ps(v, absMask);
        if (_mm_movemask_ps(_mm_cmpgt_ps(vAbs, vThresh)) == 0) {
            _mm_storeu_ps(dst + i, v);
        } else {
            dst[i + 0] = SoftLimit(src[i + 0] * gain);
            dst[i + 1] = SoftLimit(src[i + 1] * gain);
            dst[i + 2] = SoftLimit(src[i + 2] * gain);
            dst[i + 3] = SoftLimit(src[i + 3] * gain);
        }
    }
#endif
    for (; i < samples; ++i) {
        dst[i] = SoftLimit(src[i] * gain);
    }
}

void DecodeInt16ToFloat(const int16_t* src, float* dst, size_t samples, float gain) noexcept {
    if (!src || !dst || samples == 0) {
        return;
    }
    const float scale = gain * (1.0f / 32768.0f);
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128i vZero = _mm_setzero_si128();
    const __m128 vScale = _mm_set1_ps(scale);
    for (; i + 7 < samples; i += 8) {
        const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        const __m128i sign = _mm_cmplt_epi16(raw, vZero);
        const __m128i lo32 = _mm_unpacklo_epi16(raw, sign);
        const __m128i hi32 = _mm_unpackhi_epi16(raw, sign);
        _mm_storeu_ps(dst + i, _mm_mul_ps(_mm_cvtepi32_ps(lo32), vScale));
        _mm_storeu_ps(dst + i + 4, _mm_mul_ps(_mm_cvtepi32_ps(hi32), vScale));
    }
#endif
    for (; i < samples; ++i) {
        dst[i] = static_cast<float>(src[i]) * scale;
    }
}

void EncodeFloatToInt16(const float* src, int16_t* dst, size_t samples, float gain) noexcept {
    if (!src || !dst || samples == 0) {
        return;
    }
    size_t i = 0;
#if SCAMMIXER_HAS_SSE2
    const __m128 vGain = _mm_set1_ps(gain);
    const __m128 vNeg = _mm_set1_ps(-1.0f);
    const __m128 vPos = _mm_set1_ps(1.0f);
    const __m128 vScale = _mm_set1_ps(32767.0f);
    for (; i + 7 < samples; i += 8) {
        __m128 f0 = _mm_mul_ps(_mm_loadu_ps(src + i), vGain);
        __m128 f1 = _mm_mul_ps(_mm_loadu_ps(src + i + 4), vGain);
        f0 = _mm_min_ps(_mm_max_ps(f0, vNeg), vPos);
        f1 = _mm_min_ps(_mm_max_ps(f1, vNeg), vPos);
        const __m128i i0 = _mm_cvtps_epi32(_mm_mul_ps(f0, vScale));
        const __m128i i1 = _mm_cvtps_epi32(_mm_mul_ps(f1, vScale));
        const __m128i packed = _mm_packs_epi32(i0, i1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), packed);
    }
#endif
    for (; i < samples; ++i) {
        const float s = std::clamp(src[i] * gain, -1.0f, 1.0f);
        dst[i] = static_cast<int16_t>(std::lrintf(s * 32767.0f));
    }
}

} // namespace scammixer::dsp
