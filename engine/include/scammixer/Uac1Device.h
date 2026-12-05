#pragma once

#include "scammixer/AdaptiveResampler.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace scammixer {

class MixerCore;

namespace uac1 {

inline constexpr uint16_t kVendorId = 0xFFFF;
inline constexpr uint16_t kProductId = 0xCA01;
inline constexpr uint16_t kBcdUsb = 0x0110;
inline constexpr uint16_t kBcdDevice = 0x0100;
inline constexpr uint8_t kEp0MaxPacketSize = 64;
inline constexpr uint8_t kConfigurationValue = 1;
inline constexpr uint8_t kNumInterfaces = 3;

inline constexpr uint32_t kSampleRate = 48000;
inline constexpr uint8_t kChannels = 2;
inline constexpr uint8_t kBytesPerSample = 2;
inline constexpr uint8_t kBitsPerSample = 16;
inline constexpr uint16_t kFrameBytes = kChannels * kBytesPerSample; // 4 bytes
inline constexpr uint16_t kPacketSizeBytes = (kSampleRate / 1000) * kFrameBytes; // 192 bytes/ms

inline constexpr uint8_t kInterfaceAudioControl = 0;
inline constexpr uint8_t kInterfaceStreamingPlayback = 1;
inline constexpr uint8_t kInterfaceStreamingCapture = 2;

inline constexpr uint8_t kEntityPlaybackInputTerminal = 1;
inline constexpr uint8_t kEntityPlaybackFeatureUnit = 2;
inline constexpr uint8_t kEntityPlaybackOutputTerminal = 3;
inline constexpr uint8_t kEntityCaptureInputTerminal = 4;
inline constexpr uint8_t kEntityCaptureFeatureUnit = 5;
inline constexpr uint8_t kEntityCaptureOutputTerminal = 6;

inline constexpr uint8_t kEpControl = 0x00;
inline constexpr uint8_t kEpPlaybackOut = 0x01;
inline constexpr uint8_t kEpCaptureIn = 0x82;

inline constexpr int32_t kUsbipStatusOk = 0;
inline constexpr int32_t kUsbipStatusStall = -32; // -EPIPE

struct SetupPacket {
    uint8_t bmRequestType{0};
    uint8_t bRequest{0};
    uint16_t wValue{0};
    uint16_t wIndex{0};
    uint16_t wLength{0};

    static SetupPacket Parse(const uint8_t raw[8]) noexcept;

    [[nodiscard]] bool IsStandard() const noexcept { return (bmRequestType & 0x60u) == 0x00u; }
    [[nodiscard]] uint8_t Recipient() const noexcept { return bmRequestType & 0x1Fu; }
    [[nodiscard]] uint8_t ValueHigh() const noexcept { return static_cast<uint8_t>((wValue >> 8) & 0xFFu); }
    [[nodiscard]] uint8_t ValueLow() const noexcept { return static_cast<uint8_t>(wValue & 0xFFu); }
    [[nodiscard]] uint8_t IndexHigh() const noexcept { return static_cast<uint8_t>((wIndex >> 8) & 0xFFu); }
    [[nodiscard]] uint8_t IndexLow() const noexcept { return static_cast<uint8_t>(wIndex & 0xFFu); }
};

class Uac1Descriptors {
public:
    explicit Uac1Descriptors(
        std::string manufacturer = "ScamMixer",
        std::string product = "ScamMixer",
        std::string serial = "SCAMMIXER-001");

    [[nodiscard]] const std::vector<uint8_t>& DeviceDescriptor() const noexcept { return device_; }
    [[nodiscard]] const std::vector<uint8_t>& ConfigurationDescriptor() const noexcept { return config_; }
    [[nodiscard]] const std::vector<uint8_t>* FindDescriptor(uint8_t type, uint8_t index) const noexcept;

private:
    std::vector<uint8_t> device_;
    std::vector<uint8_t> config_;
    std::array<std::vector<uint8_t>, 4> strings_;
};

// Full USB Audio Class 1.0 composite device (Speaker playback -> MixerCore virtual input 3,
// MixerCore virtual output 1 -> Microphone capture) speaking directly to Windows usbaudio.sys.
class Uac1Device {
public:
    Uac1Device();

    void BindMixer(MixerCore* mixer) noexcept;
    void ConfigureSampleRate(uint32_t mixerSampleRate);
    void ResetSessionState() noexcept;

    struct ControlResult {
        std::vector<uint8_t> data;
        int32_t status{kUsbipStatusOk};
    };

    ControlResult HandleControl(const SetupPacket& setup, const uint8_t* outData, size_t outLen);

    // Processes incoming 48 kHz 16-bit stereo PCM from Windows playback ("Lautsprecher (ScamMixer)")
    // and feeds it into MixerCore virtual input slot 3.
    size_t WritePlaybackPcm(const uint8_t* pcmBytes, size_t byteCount);

    // Pulls mixed audio from MixerCore virtual output slot 1, converts to 48 kHz 16-bit stereo PCM,
    // and fills `outBytes` for Windows recording ("Mikrofon (ScamMixer)").
    void ReadCapturePcm(uint8_t* outBytes, size_t byteCount);

    [[nodiscard]] bool IsConfigured() const noexcept;
    [[nodiscard]] bool IsPlaybackActive() const noexcept;
    [[nodiscard]] bool IsCaptureActive() const noexcept;
    [[nodiscard]] const Uac1Descriptors& Descriptors() const noexcept { return descriptors_; }

private:
    ControlResult HandleStandard(const SetupPacket& setup);
    ControlResult HandleSamplingRate(const SetupPacket& setup, const uint8_t* outData, size_t outLen);
    ControlResult HandleFeatureUnit(const SetupPacket& setup, const uint8_t* outData, size_t outLen);
    static float Q8VolumeToLinear(int16_t q8, bool muted) noexcept;

    Uac1Descriptors descriptors_;
    mutable std::mutex stateMutex_;

    MixerCore* mixer_{nullptr};
    uint32_t mixerSampleRate_{48000};
    uint8_t configuration_{0};
    std::array<uint8_t, 3> altSetting_{0, 0, 0};

    bool playbackMute_{false};
    int16_t playbackVolumeQ8_{0};
    float playbackGainLinear_{1.0f};
    bool captureMute_{false};
    int16_t captureVolumeQ8_{0};
    float captureGainLinear_{1.0f};

    AdaptiveResampler playbackResampler_;
    AdaptiveResampler captureResampler_;

    std::vector<float> playbackFloatIn_;
    std::vector<float> playbackFloatOut_;
    std::vector<float> captureFloatIn_;
    std::vector<float> captureFloatOut_;

    // Frame-alignment staging for non-4-byte-aligned USB reads/writes
    std::array<uint8_t, kFrameBytes> playbackRemainder_{};
    size_t playbackRemainderBytes_{0};
    std::array<uint8_t, kFrameBytes> captureFrame_{};
    size_t captureCarryBytes_{0};
};

} // namespace uac1
} // namespace scammixer
