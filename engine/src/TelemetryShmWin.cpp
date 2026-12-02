#include "scammixer/TelemetryShm.h"
#include "scammixer/Types.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstring>

namespace scammixer {

TelemetryShmPublisher::~TelemetryShmPublisher() {
    Close();
}

bool TelemetryShmPublisher::Open() {
    Close();
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        sizeof(SmTelemetrySnapshot),
        SCAMMIXER_TELEMETRY_SHM_NAME);
    if (!hMap) {
        return false;
    }
    void* view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SmTelemetrySnapshot));
    if (!view) {
        CloseHandle(hMap);
        return false;
    }

    mappingHandle_ = hMap;
    view_ = static_cast<SmTelemetrySnapshot*>(view);
    std::memset(view_, 0, sizeof(SmTelemetrySnapshot));
    view_->version = kTelemetryVersion;
    seq_ = 0;
    return true;
}

void TelemetryShmPublisher::Close() {
    if (view_) {
        UnmapViewOfFile(view_);
        view_ = nullptr;
    }
    if (mappingHandle_) {
        CloseHandle(static_cast<HANDLE>(mappingHandle_));
        mappingHandle_ = nullptr;
    }
}

void TelemetryShmPublisher::Publish(const SmTelemetrySnapshot& snapshot) noexcept {
    if (!view_) {
        return;
    }
    // Seqlock write protocol: odd sequence = write in progress, even = consistent snapshot
    ++seq_;
    std::atomic_ref<uint64_t> seqRef(view_->sequence);
    seqRef.store(seq_, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_release);

    std::memcpy(&view_->engineRunning, &snapshot.engineRunning, sizeof(SmTelemetrySnapshot) - offsetof(SmTelemetrySnapshot, engineRunning));
    view_->version = kTelemetryVersion;

    std::atomic_thread_fence(std::memory_order_release);
    ++seq_;
    seqRef.store(seq_, std::memory_order_release);
}

bool TelemetryShmPublisher::ReadLatest(SmTelemetrySnapshot& outSnapshot) const noexcept {
    if (!view_) {
        return false;
    }
    std::atomic_ref<const uint64_t> seqRef(view_->sequence);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint64_t s1 = seqRef.load(std::memory_order_acquire);
        if ((s1 & 1ULL) != 0) {
            continue;
        }
        std::memcpy(&outSnapshot, view_, sizeof(SmTelemetrySnapshot));
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint64_t s2 = seqRef.load(std::memory_order_acquire);
        if (s1 == s2) {
            return true;
        }
    }
    return false;
}

} // namespace scammixer
