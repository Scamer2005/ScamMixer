#include "scammixer/MixerCore.h"

#include <algorithm>
#include <cstring>

namespace scammixer {

MixerCore::MixerCore() {
    Configure(48000, 256);
}

void MixerCore::Configure(uint32_t sampleRate, uint32_t blockFrames) {
    sampleRate_ = std::max<uint32_t>(8000, sampleRate);
    blockFrames_ = std::clamp<uint32_t>(blockFrames, 32, kMaxBlockFrames);
    targetFillFrames_ = static_cast<size_t>(blockFrames_) * 2;

    // 16x block capacity prevents overflow under scheduling jitter while keeping latency low
    const size_t ringCapacity = std::max<size_t>(blockFrames_ * 16, 4096);
    for (auto& ring : inputRings_) {
        ring.Resize(ringCapacity, kStereoChannels);
    }
    for (auto& ring : outputRings_) {
        ring.Resize(ringCapacity, kStereoChannels);
    }

    channelScratch_.assign(kMaxBlockFrames * kStereoChannels, 0.0f);
    mixBus_.assign(kMaxBlockFrames * kStereoChannels, 0.0f);
    outScratch_.assign(kMaxBlockFrames * kStereoChannels, 0.0f);

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        inputSmoothers_[i].Configure(sampleRate_, 5.0f);
        const float lin = dsp::DbToLinear(inputControls_[i].gainDb.load(std::memory_order_relaxed));
        inputSmoothers_[i].Snap(lin);
    }
    for (uint32_t i = 0; i < kTotalOutputs; ++i) {
        outputSmoothers_[i].Configure(sampleRate_, 5.0f);
        const float lin = dsp::DbToLinear(outputControls_[i].gainDb.load(std::memory_order_relaxed));
        outputSmoothers_[i].Snap(lin);
    }

    telemetry_.xrunCount.store(0, std::memory_order_relaxed);
}

void MixerCore::ResetBuffers() noexcept {
    for (auto& ring : inputRings_) {
        ring.Reset();
    }
    for (auto& ring : outputRings_) {
        ring.Reset();
    }
}

size_t MixerCore::PushInputFrames(uint32_t inputIndex, const float* interleavedStereo, size_t frames) noexcept {
    if (inputIndex >= kTotalInputs) {
        return 0;
    }
    const size_t pushed = inputRings_[inputIndex].Push(interleavedStereo, frames);
    if (pushed < frames) {
        telemetry_.xrunCount.fetch_add(1, std::memory_order_relaxed);
    }
    return pushed;
}

size_t MixerCore::PopOutputFrames(uint32_t outputIndex, float* outInterleavedStereo, size_t frames) noexcept {
    if (outputIndex >= kTotalOutputs || outInterleavedStereo == nullptr || frames == 0) {
        return 0;
    }
    const size_t popped = outputRings_[outputIndex].Pop(outInterleavedStereo, frames);
    if (popped < frames) {
        // Fill missing tail with silence rather than leaving uninitialized buffer noise
        std::memset(
            outInterleavedStereo + popped * kStereoChannels,
            0,
            (frames - popped) * kStereoChannels * sizeof(float));
        if (outputControls_[outputIndex].enabled.load(std::memory_order_relaxed)) {
            telemetry_.xrunCount.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return popped;
}

size_t MixerCore::InputAvailableFrames(uint32_t inputIndex) const noexcept {
    if (inputIndex >= kTotalInputs) return 0;
    return inputRings_[inputIndex].AvailableReadFrames();
}

size_t MixerCore::OutputAvailableFrames(uint32_t outputIndex) const noexcept {
    if (outputIndex >= kTotalOutputs) return 0;
    return outputRings_[outputIndex].AvailableReadFrames();
}

size_t MixerCore::OutputWritableFrames(uint32_t outputIndex) const noexcept {
    if (outputIndex >= kTotalOutputs) return 0;
    return outputRings_[outputIndex].AvailableWriteFrames();
}

void MixerCore::SetInputEnabled(uint32_t index, bool enabled) noexcept {
    if (index < kTotalInputs) {
        inputControls_[index].enabled.store(enabled, std::memory_order_relaxed);
    }
}

void MixerCore::SetInputGainDb(uint32_t index, float gainDb) noexcept {
    if (index < kTotalInputs) {
        inputControls_[index].gainDb.store(std::clamp(gainDb, dsp::kMinDb, dsp::kMaxDb), std::memory_order_relaxed);
    }
}

void MixerCore::SetInputMute(uint32_t index, bool muted) noexcept {
    if (index < kTotalInputs) {
        inputControls_[index].muted.store(muted, std::memory_order_relaxed);
    }
}

void MixerCore::SetInputSolo(uint32_t index, bool solo) noexcept {
    if (index < kTotalInputs) {
        inputControls_[index].solo.store(solo, std::memory_order_relaxed);
    }
}

void MixerCore::SetOutputEnabled(uint32_t index, bool enabled) noexcept {
    if (index < kTotalOutputs) {
        outputControls_[index].enabled.store(enabled, std::memory_order_relaxed);
    }
}

void MixerCore::SetOutputGainDb(uint32_t index, float gainDb) noexcept {
    if (index < kTotalOutputs) {
        outputControls_[index].gainDb.store(std::clamp(gainDb, dsp::kMinDb, dsp::kMaxDb), std::memory_order_relaxed);
    }
}

void MixerCore::SetOutputMute(uint32_t index, bool muted) noexcept {
    if (index < kTotalOutputs) {
        outputControls_[index].muted.store(muted, std::memory_order_relaxed);
    }
}

void MixerCore::ProcessBlock(size_t frames) noexcept {
    if (frames == 0) {
        return;
    }
    const size_t nFrames = std::min<size_t>(frames, kMaxBlockFrames);
    const size_t nSamples = nFrames * kStereoChannels;

    // Determine if any enabled channel has Solo engaged
    bool anySoloActive = false;
    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        if (inputControls_[i].enabled.load(std::memory_order_relaxed) &&
            inputControls_[i].solo.load(std::memory_order_relaxed)) {
            anySoloActive = true;
            break;
        }
    }

    std::memset(mixBus_.data(), 0, nSamples * sizeof(float));

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        const bool enabled = inputControls_[i].enabled.load(std::memory_order_relaxed);
        const bool muted = inputControls_[i].muted.load(std::memory_order_relaxed);
        const bool solo = inputControls_[i].solo.load(std::memory_order_relaxed);

        if (!enabled) {
            inputRings_[i].Discard(inputRings_[i].AvailableReadFrames());
            telemetry_.inputMeters[i] = dsp::MeterStats{};
            inputSmoothers_[i].SetTarget(0.0f);
            continue;
        }

        // Prevent runaway ringbuffer latency buildup if producer slightly outpaces consumer
        const size_t avail = inputRings_[i].AvailableReadFrames();
        const size_t maxAllowedFill = targetFillFrames_ * 3;
        if (avail > maxAllowedFill) {
            inputRings_[i].Discard(avail - targetFillFrames_);
        }

        const size_t popped = inputRings_[i].Pop(channelScratch_.data(), nFrames);
        if (popped < nFrames) {
            std::memset(
                channelScratch_.data() + popped * kStereoChannels,
                0,
                (nFrames - popped) * kStereoChannels * sizeof(float));
        }

        const bool audible = !muted && (!anySoloActive || solo);
        const float targetGain = audible
            ? dsp::DbToLinear(inputControls_[i].gainDb.load(std::memory_order_relaxed))
            : 0.0f;
        inputSmoothers_[i].SetTarget(targetGain);

        for (size_t f = 0; f < nFrames; ++f) {
            const float g = inputSmoothers_[i].Next();
            const size_t idx = f * 2;
            channelScratch_[idx] *= g;
            channelScratch_[idx + 1] *= g;
            mixBus_[idx] += channelScratch_[idx];
            mixBus_[idx + 1] += channelScratch_[idx + 1];
        }

        // Pre-fader / post-channel gain meter reflects real channel contribution
        telemetry_.inputMeters[i] = dsp::ComputeStereoMeter(channelScratch_.data(), nFrames);
    }

    // Route final mix independently to Hardware Output (0) and Virtual ScamMixer Out (1)
    for (uint32_t outIdx = 0; outIdx < kTotalOutputs; ++outIdx) {
        const bool outEnabled = outputControls_[outIdx].enabled.load(std::memory_order_relaxed);
        const bool outMuted = outputControls_[outIdx].muted.load(std::memory_order_relaxed);

        if (!outEnabled) {
            outputSmoothers_[outIdx].SetTarget(0.0f);
            telemetry_.outputMeters[outIdx] = dsp::MeterStats{};
            // Keep ring cleared when disabled so re-enabling starts fresh with low latency
            outputRings_[outIdx].Reset();
            continue;
        }

        const float outGain = outMuted
            ? 0.0f
            : dsp::DbToLinear(outputControls_[outIdx].gainDb.load(std::memory_order_relaxed));
        outputSmoothers_[outIdx].SetTarget(outGain);

        for (size_t f = 0; f < nFrames; ++f) {
            const float g = outputSmoothers_[outIdx].Next();
            const size_t idx = f * 2;
            outScratch_[idx] = dsp::SoftLimit(mixBus_[idx] * g);
            outScratch_[idx + 1] = dsp::SoftLimit(mixBus_[idx + 1] * g);
        }

        telemetry_.outputMeters[outIdx] = dsp::ComputeStereoMeter(outScratch_.data(), nFrames);

        // If consumer hasn't drained fast enough, drop oldest frames rather than stalling mixer thread
        if (outputRings_[outIdx].AvailableWriteFrames() < nFrames) {
            outputRings_[outIdx].Discard(nFrames);
            telemetry_.xrunCount.fetch_add(1, std::memory_order_relaxed);
        }
        outputRings_[outIdx].Push(outScratch_.data(), nFrames);
    }
}

} // namespace scammixer
