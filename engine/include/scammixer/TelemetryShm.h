#pragma once

#include "scammixer/EngineApi.h"

#include <cstdint>

namespace scammixer {

class TelemetryShmPublisher {
public:
    TelemetryShmPublisher() = default;
    ~TelemetryShmPublisher();

    TelemetryShmPublisher(const TelemetryShmPublisher&) = delete;
    TelemetryShmPublisher& operator=(const TelemetryShmPublisher&) = delete;

    bool Open();
    void Close();

    // Lock-free seqlock-fenced write into shared memory
    void Publish(const SmTelemetrySnapshot& snapshot) noexcept;

    // Thread-safe copy out for direct API polling fallback
    bool ReadLatest(SmTelemetrySnapshot& outSnapshot) const noexcept;

private:
    void* mappingHandle_{nullptr};
    SmTelemetrySnapshot* view_{nullptr};
    uint64_t seq_{0};
};

} // namespace scammixer
