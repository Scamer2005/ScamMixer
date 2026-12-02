#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace scammixer {

// Wait-free / Lock-free Single-Producer Single-Consumer (SPSC) stereo float ringbuffer.
// All memory is pre-allocated during initialization; Push/Pop never allocate, lock, or throw.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
class LockFreeRingBuffer {
public:
    LockFreeRingBuffer() = default;

    explicit LockFreeRingBuffer(size_t capacityFrames, uint32_t channels = 2) {
        Resize(capacityFrames, channels);
    }

    // Not real-time safe — call only when streams are stopped.
    void Resize(size_t capacityFrames, uint32_t channels = 2) {
        // Round up to power of two for fast bitmask wrap-around
        size_t pow2 = 1;
        const size_t minCap = std::max<size_t>(capacityFrames, 256);
        while (pow2 < minCap) {
            pow2 <<= 1;
        }
        capacityFrames_ = pow2;
        mask_ = pow2 - 1;
        channels_ = std::max<uint32_t>(1, channels);
        buffer_.assign(capacityFrames_ * channels_, 0.0f);
        Reset();
    }

    void Reset() noexcept {
        writePos_.store(0, std::memory_order_relaxed);
        readPos_.store(0, std::memory_order_relaxed);
    }

    [[nodiscard]] size_t CapacityFrames() const noexcept { return capacityFrames_; }
    [[nodiscard]] uint32_t Channels() const noexcept { return channels_; }

    [[nodiscard]] size_t AvailableReadFrames() const noexcept {
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t r = readPos_.load(std::memory_order_relaxed);
        return w - r;
    }

    [[nodiscard]] size_t AvailableWriteFrames() const noexcept {
        const size_t r = readPos_.load(std::memory_order_acquire);
        const size_t w = writePos_.load(std::memory_order_relaxed);
        return capacityFrames_ - (w - r);
    }

    // Producer-only: returns number of frames actually written.
    size_t Push(const float* interleavedData, size_t frameCount) noexcept {
        if (frameCount == 0 || capacityFrames_ == 0 || interleavedData == nullptr) {
            return 0;
        }
        const size_t r = readPos_.load(std::memory_order_acquire);
        const size_t w = writePos_.load(std::memory_order_relaxed);
        const size_t avail = capacityFrames_ - (w - r);
        const size_t toWrite = std::min(frameCount, avail);
        if (toWrite == 0) {
            return 0;
        }

        const size_t startIdx = w & mask_;
        const size_t firstPart = std::min(toWrite, capacityFrames_ - startIdx);
        const size_t secondPart = toWrite - firstPart;

        std::memcpy(
            buffer_.data() + startIdx * channels_,
            interleavedData,
            firstPart * channels_ * sizeof(float));

        if (secondPart > 0) {
            std::memcpy(
                buffer_.data(),
                interleavedData + firstPart * channels_,
                secondPart * channels_ * sizeof(float));
        }

        writePos_.store(w + toWrite, std::memory_order_release);
        return toWrite;
    }

    // Consumer-only: returns number of frames actually read.
    size_t Pop(float* outInterleavedData, size_t frameCount) noexcept {
        if (frameCount == 0 || capacityFrames_ == 0 || outInterleavedData == nullptr) {
            return 0;
        }
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t r = readPos_.load(std::memory_order_relaxed);
        const size_t avail = w - r;
        const size_t toRead = std::min(frameCount, avail);
        if (toRead == 0) {
            return 0;
        }

        const size_t startIdx = r & mask_;
        const size_t firstPart = std::min(toRead, capacityFrames_ - startIdx);
        const size_t secondPart = toRead - firstPart;

        std::memcpy(
            outInterleavedData,
            buffer_.data() + startIdx * channels_,
            firstPart * channels_ * sizeof(float));

        if (secondPart > 0) {
            std::memcpy(
                outInterleavedData + firstPart * channels_,
                buffer_.data(),
                secondPart * channels_ * sizeof(float));
        }

        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    // Consumer-only: drop oldest frames to recover from overrun without blocking.
    size_t Discard(size_t frameCount) noexcept {
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t r = readPos_.load(std::memory_order_relaxed);
        const size_t avail = w - r;
        const size_t toDiscard = std::min(frameCount, avail);
        readPos_.store(r + toDiscard, std::memory_order_release);
        return toDiscard;
    }

private:
    alignas(64) std::atomic<size_t> writePos_{0};
    alignas(64) std::atomic<size_t> readPos_{0};
    size_t capacityFrames_{0};
    size_t mask_{0};
    uint32_t channels_{2};
    std::vector<float> buffer_;
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

} // namespace scammixer
