#include "scammixer/MixerCore.h"

#include <algorithm>
#include <cstring>

namespace scammixer {

MixerCore::MixerCore() {
    for (auto& c : inputControls_) {
        for (uint32_t o = 0; o < kTotalOutputs; ++o) {
            c.routeToOutput[o].store(true, std::memory_order_relaxed);
        }
    }
    Configure(48000, 256);
}

void MixerCore::Configure(uint32_t sampleRate, uint32_t blockFrames) {
    sampleRate_ = std::max<uint32_t>(8000, sampleRate);
    blockFrames_ = std::clamp<uint32_t>(blockFrames, 32, kMaxBlockFrames);
    // Cover at least 16ms so 10ms Windows WASAPI Shared & 10ms USB UAC1 blocks never underrun
    targetFillFrames_ = std::max<size_t>(
        static_cast<size_t>(blockFrames_) * 3,
        (static_cast<size_t>(sampleRate_) * 16) / 1000);

    // >= 32x block / >= 8192 frames prevents overflow under 2-3 USB URB bursts
    const size_t ringCapacity = std::max<size_t>(
        static_cast<size_t>(blockFrames_) * 32,
        std::max<size_t>(targetFillFrames_ * 8, 8192));
    for (auto& ring : inputRings_) {
        ring.Resize(ringCapacity, kStereoChannels);
    }
    for (auto& ring : outputRings_) {
        ring.Resize(ringCapacity, kStereoChannels);
    }

    channelScratch_.assign(kMaxBlockFrames * kStereoChannels, 0.0f);
    for (auto& bus : mixBuses_) {
        bus.assign(kMaxBlockFrames * kStereoChannels, 0.0f);
    }
    outScratch_.assign(kMaxBlockFrames * kStereoChannels, 0.0f);

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        inputSmoothers_[i].Configure(sampleRate_, 5.0f);
        const float lin = dsp::DbToLinear(inputControls_[i].gainDb.load(std::memory_order_relaxed));
        inputSmoothers_[i].Snap(lin);
    }
    for (uint32_t o = 0; o < kTotalOutputs; ++o) {
        outputSmoothers_[o].Configure(sampleRate_, 5.0f);
        const float lin = dsp::DbToLinear(outputControls_[o].gainDb.load(std::memory_order_relaxed));
        outputSmoothers_[o].Snap(lin);

        for (uint32_t i = 0; i < kTotalInputs; ++i) {
            sendSmoothers_[o][i].Configure(sampleRate_, 5.0f);
            const bool routed = inputControls_[i].routeToOutput[o].load(std::memory_order_relaxed);
            sendSmoothers_[o][i].Snap(routed ? 1.0f : 0.0f);
        }
    }

    inputPrimed_.fill(false);
    inputPrimeWaitBlocks_.fill(0);
    telemetry_.xrunCount.store(0, std::memory_order_relaxed);
}

void MixerCore::ResetBuffers() noexcept {
    for (auto& ring : inputRings_) {
        ring.Reset();
    }
    for (auto& ring : outputRings_) {
        ring.Reset();
    }
    inputPrimed_.fill(false);
    inputPrimeWaitBlocks_.fill(0);
}

void MixerCore::SetInputStartupPrimeFrames(size_t primeFrames) noexcept {
    inputPrimeFrames_ = primeFrames;
    inputPrimed_.fill(false);
    inputPrimeWaitBlocks_.fill(0);
}

void MixerCore::PrefillOutputSilence() noexcept {
    std::memset(outScratch_.data(), 0, std::min(outScratch_.size(), targetFillFrames_ * kStereoChannels) * sizeof(float));
    const size_t chunk = std::min<size_t>(targetFillFrames_, kMaxBlockFrames);
    for (auto& ring : outputRings_) {
        ring.Reset();
        size_t seeded = 0;
        while (seeded < targetFillFrames_) {
            const size_t n = std::min<size_t>(chunk, targetFillFrames_ - seeded);
            const size_t pushed = ring.Push(outScratch_.data(), n);
            if (pushed == 0) break;
            seeded += pushed;
        }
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

void MixerCore::SetInputRouting(uint32_t index, uint32_t outputIndex, bool enabled) noexcept {
    if (index < kTotalInputs && outputIndex < kTotalOutputs) {
        inputControls_[index].routeToOutput[outputIndex].store(enabled, std::memory_order_relaxed);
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

    for (auto& bus : mixBuses_) {
        std::memset(bus.data(), 0, nSamples * sizeof(float));
    }

    std::array<bool, kTotalOutputs> busHasSignal{};

    for (uint32_t i = 0; i < kTotalInputs; ++i) {
        const bool enabled = inputControls_[i].enabled.load(std::memory_order_relaxed);
        const bool muted = inputControls_[i].muted.load(std::memory_order_relaxed);
        const bool solo = inputControls_[i].solo.load(std::memory_order_relaxed);

        if (!enabled) {
            inputRings_[i].Discard(inputRings_[i].AvailableReadFrames());
            inputPrimed_[i] = false;
            inputPrimeWaitBlocks_[i] = 0;
            telemetry_.inputMeters[i] = dsp::MeterStats{};
            inputSmoothers_[i].SetTarget(0.0f);
            inputSmoothers_[i].AdvanceSilent(nFrames);
            for (uint32_t o = 0; o < kTotalOutputs; ++o) {
                sendSmoothers_[o][i].SetTarget(0.0f);
                sendSmoothers_[o][i].AdvanceSilent(nFrames);
            }
            continue;
        }

        // Prevent runaway ringbuffer latency buildup only when truly drifting (> ~70ms),
        // never dropping normal 2-3 USB URB startup bursts (~30ms).
        size_t avail = inputRings_[i].AvailableReadFrames();
        const size_t maxAllowedFill = std::max<size_t>(
            targetFillFrames_ * 4,
            (static_cast<size_t>(sampleRate_) * 70) / 1000);
        if (avail > maxAllowedFill) {
            inputRings_[i].Discard(avail - targetFillFrames_);
            avail = inputRings_[i].AvailableReadFrames();
        }

        size_t popped = 0;
        if (inputPrimeFrames_ > 0 && !inputPrimed_[i]) {
            if (avail == 0) {
                inputPrimeWaitBlocks_[i] = 0;
            } else if (avail >= inputPrimeFrames_ || inputPrimeWaitBlocks_[i] >= 3) {
                inputPrimed_[i] = true;
                inputPrimeWaitBlocks_[i] = 0;
            } else {
                ++inputPrimeWaitBlocks_[i];
            }
        }

        if (inputPrimeFrames_ == 0 || inputPrimed_[i]) {
            popped = inputRings_[i].Pop(channelScratch_.data(), nFrames);
            if (popped < nFrames) {
                // Stream stalled/ended; re-arm startup jitter cushion for next burst
                inputPrimed_[i] = false;
                inputPrimeWaitBlocks_[i] = 0;
            }
        }

        const bool audible = !muted && (!anySoloActive || solo);
        const float targetGain = audible
            ? dsp::DbToLinear(inputControls_[i].gainDb.load(std::memory_order_relaxed))
            : 0.0f;
        inputSmoothers_[i].SetTarget(targetGain);

        for (uint32_t outIdx = 0; outIdx < kTotalOutputs; ++outIdx) {
            const bool sendEnabled = inputControls_[i].routeToOutput[outIdx].load(std::memory_order_relaxed);
            sendSmoothers_[outIdx][i].SetTarget(sendEnabled ? 1.0f : 0.0f);
        }

        // Fast-path: no frames popped or fully muted and settled -> zero audio signal
        if (popped == 0 || (targetGain == 0.0f && inputSmoothers_[i].IsSettled())) {
            inputSmoothers_[i].AdvanceSilent(nFrames);
            sendSmoothers_[0][i].AdvanceSilent(nFrames);
            sendSmoothers_[1][i].AdvanceSilent(nFrames);
            telemetry_.inputMeters[i] = dsp::MeterStats{};
            continue;
        }

        if (popped < nFrames) {
            std::memset(
                channelScratch_.data() + popped * kStereoChannels,
                0,
                (nFrames - popped) * kStereoChannels * sizeof(float));
        }

        if (inputSmoothers_[i].IsSettled()) {
            const float g = inputSmoothers_[i].Current();
            dsp::MultiplyBuffer(channelScratch_.data(), g, nSamples);
        } else {
            for (size_t f = 0; f < nFrames; ++f) {
                const float g = inputSmoothers_[i].Next();
                const size_t idx = f * 2;
                channelScratch_[idx] *= g;
                channelScratch_[idx + 1] *= g;
            }
        }

        // Pre-bus post-fader channel meter reflects channel's active signal
        const dsp::MeterStats chMeter = dsp::ComputeStereoMeter(channelScratch_.data(), nFrames);
        telemetry_.inputMeters[i] = chMeter;

        if (chMeter.peakLeft == 0.0f && chMeter.peakRight == 0.0f) {
            sendSmoothers_[0][i].AdvanceSilent(nFrames);
            sendSmoothers_[1][i].AdvanceSilent(nFrames);
            continue;
        }

        // Route independently into Hardware Output bus (0) and Virtual ScamMixer Out bus (1)
        const float* ch = channelScratch_.data();
        for (uint32_t outIdx = 0; outIdx < kTotalOutputs; ++outIdx) {
            float* bus = mixBuses_[outIdx].data();
            if (sendSmoothers_[outIdx][i].IsSettled()) {
                const float sendGain = sendSmoothers_[outIdx][i].Current();
                if (sendGain <= 0.0f) {
                    continue;
                }
                busHasSignal[outIdx] = true;
                dsp::AccumulateScaledBuffer(bus, ch, sendGain, nSamples);
            } else {
                busHasSignal[outIdx] = true;
                for (size_t f = 0; f < nFrames; ++f) {
                    const float sendGain = sendSmoothers_[outIdx][i].Next();
                    if (sendGain > 0.0f) {
                        const size_t idx = f * 2;
                        bus[idx] += ch[idx] * sendGain;
                        bus[idx + 1] += ch[idx + 1] * sendGain;
                    }
                }
            }
        }
    }

    // Apply output master gain + soft limit per independent bus
    for (uint32_t outIdx = 0; outIdx < kTotalOutputs; ++outIdx) {
        const bool outEnabled = outputControls_[outIdx].enabled.load(std::memory_order_relaxed);
        const bool outMuted = outputControls_[outIdx].muted.load(std::memory_order_relaxed);

        if (!outEnabled) {
            outputSmoothers_[outIdx].SetTarget(0.0f);
            outputSmoothers_[outIdx].AdvanceSilent(nFrames);
            telemetry_.outputMeters[outIdx] = dsp::MeterStats{};
            outputRings_[outIdx].Reset();
            continue;
        }

        const float outGain = outMuted
            ? 0.0f
            : dsp::DbToLinear(outputControls_[outIdx].gainDb.load(std::memory_order_relaxed));
        outputSmoothers_[outIdx].SetTarget(outGain);

        if (!busHasSignal[outIdx] || (outGain == 0.0f && outputSmoothers_[outIdx].IsSettled())) {
            outputSmoothers_[outIdx].AdvanceSilent(nFrames);
            telemetry_.outputMeters[outIdx] = dsp::MeterStats{};
            std::memset(outScratch_.data(), 0, nSamples * sizeof(float));
        } else {
            const float* bus = mixBuses_[outIdx].data();
            float* outPtr = outScratch_.data();
            if (outputSmoothers_[outIdx].IsSettled()) {
                dsp::SoftLimitScaledCopy(outPtr, bus, outputSmoothers_[outIdx].Current(), nSamples);
            } else {
                for (size_t f = 0; f < nFrames; ++f) {
                    const float g = outputSmoothers_[outIdx].Next();
                    const size_t idx = f * 2;
                    outPtr[idx] = dsp::SoftLimit(bus[idx] * g);
                    outPtr[idx + 1] = dsp::SoftLimit(bus[idx + 1] * g);
                }
            }
            telemetry_.outputMeters[outIdx] = dsp::ComputeStereoMeter(outScratch_.data(), nFrames);
        }

        if (outputRings_[outIdx].AvailableWriteFrames() < nFrames) {
            outputRings_[outIdx].Discard(nFrames);
            telemetry_.xrunCount.fetch_add(1, std::memory_order_relaxed);
        }
        outputRings_[outIdx].Push(outScratch_.data(), nFrames);
    }
}

} // namespace scammixer
