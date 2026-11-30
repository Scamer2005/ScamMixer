#pragma once

#include "scammixer/EngineApi.h"
#include "scammixer/Types.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace scammixer {

struct DiscoveredDevice {
    std::wstring id;
    std::wstring name;
    EndpointDirection direction{EndpointDirection::Capture};
    AudioBackendMode preferredMode{AudioBackendMode::WasapiShared};
    uint32_t defaultSampleRate{48000};
    uint32_t channels{2};
    bool isDefault{false};
    bool isVirtualScamMixer{false};
    bool isVirtualOutRenderSink{false};
};

class DeviceManager {
public:
    using DeviceEventCallback = std::function<void()>;

    DeviceManager();
    ~DeviceManager();

    DeviceManager(const DeviceManager&) = delete;
    DeviceManager& operator=(const DeviceManager&) = delete;

    bool Initialize();
    void Shutdown();

    void Refresh();
    void SetOnDeviceChangeCallback(DeviceEventCallback cb);

    [[nodiscard]] std::vector<DiscoveredDevice> GetDevicesSnapshot() const;
    [[nodiscard]] std::wstring FindVirtualInputDeviceId() const;
    [[nodiscard]] std::wstring FindVirtualOutputRenderSinkId() const;
    [[nodiscard]] std::wstring FindVirtualOutputCaptureDeviceId() const;
    [[nodiscard]] uint64_t ChangeCounter() const noexcept { return changeCounter_.load(std::memory_order_acquire); }

    void NotifyDeviceEvent() noexcept;

private:
    class NotificationClient;

    mutable std::mutex mutex_;
    std::vector<DiscoveredDevice> devices_;
    std::atomic<uint64_t> changeCounter_{0};
    DeviceEventCallback onChange_;

    void* enumerator_{nullptr};         // IMMDeviceEnumerator*
    NotificationClient* notifClient_{nullptr};
    bool comInitialized_{false};
};

} // namespace scammixer
