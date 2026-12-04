#pragma once

#include "scammixer/Uac1Device.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace scammixer {

class MixerCore;

// Hosts the in-process USB/IP + UAC1 composite audio server on 127.0.0.1 and
// attaches it cleanly to Windows' WHQL-signed usbip2_ude virtual host controller
// so built-in Microsoft usbaudio.sys exposes "Lautsprecher (ScamMixer)" and
// "Mikrofon (ScamMixer)" with zero custom unsigned kernel drivers.
class VirtualAudioBridge {
public:
    VirtualAudioBridge() = default;
    ~VirtualAudioBridge();

    VirtualAudioBridge(const VirtualAudioBridge&) = delete;
    VirtualAudioBridge& operator=(const VirtualAudioBridge&) = delete;

    bool Start(MixerCore* mixer, uint32_t mixerSampleRate);
    void UpdateMixerSampleRate(uint32_t mixerSampleRate);
    void Stop();

    [[nodiscard]] bool IsAttached() const noexcept { return attached_.load(std::memory_order_acquire); }
    [[nodiscard]] bool IsDriverAvailable() const noexcept { return driverToolFound_.load(std::memory_order_acquire); }

private:
    void ServerThreadMain();
    void AttachThreadMain();
    void HandleClientSocket(uintptr_t clientSock);
    void DetachLocalPorts(const std::wstring& usbipExePath);

    uac1::Uac1Device device_;
    std::atomic<bool> running_{false};
    std::atomic<bool> attached_{false};
    std::atomic<bool> driverToolFound_{false};
    std::atomic<uint16_t> tcpPort_{0};
    std::atomic<uintptr_t> listenSocket_{static_cast<uintptr_t>(~0ULL)};
    std::atomic<uintptr_t> activeClientSocket_{static_cast<uintptr_t>(~0ULL)};

    std::wstring usbipExePath_;
    std::thread serverThread_;
    std::thread attachThread_;
};

} // namespace scammixer
