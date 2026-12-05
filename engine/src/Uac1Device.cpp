#include "scammixer/Uac1Device.h"
#include "scammixer/DspUtils.h"
#include "scammixer/MixerCore.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace scammixer::uac1 {

namespace {

constexpr uint8_t kDescDevice = 0x01;
constexpr uint8_t kDescConfiguration = 0x02;
constexpr uint8_t kDescString = 0x03;
constexpr uint8_t kDescInterface = 0x04;
constexpr uint8_t kDescEndpoint = 0x05;
constexpr uint8_t kDescDeviceQualifier = 0x06;
constexpr uint8_t kDescCsInterface = 0x24;
constexpr uint8_t kDescCsEndpoint = 0x25;

constexpr uint8_t kReqGetStatus = 0x00;
constexpr uint8_t kReqClearFeature = 0x01;
constexpr uint8_t kReqSetFeature = 0x03;
constexpr uint8_t kReqSetAddress = 0x05;
constexpr uint8_t kReqGetDescriptor = 0x06;
constexpr uint8_t kReqGetConfiguration = 0x08;
constexpr uint8_t kReqSetConfiguration = 0x09;
constexpr uint8_t kReqGetInterface = 0x0A;
constexpr uint8_t kReqSetInterface = 0x0B;
constexpr uint8_t kReqSynchFrame = 0x0C;

constexpr uint8_t kRecipientInterface = 0x01;
constexpr uint8_t kRecipientEndpoint = 0x02;

constexpr uint8_t kAudioSetCur = 0x01;
constexpr uint8_t kAudioGetCur = 0x81;
constexpr uint8_t kAudioGetMin = 0x82;
constexpr uint8_t kAudioGetMax = 0x83;
constexpr uint8_t kAudioGetRes = 0x84;

constexpr uint8_t kSelectorMute = 0x01;
constexpr uint8_t kSelectorVolume = 0x02;
constexpr uint8_t kSelectorSamplingFreq = 0x01;

constexpr int16_t kVolumeMinQ8 = static_cast<int16_t>(-60 * 256); // -60.0 dB
constexpr int16_t kVolumeMaxQ8 = 0;                                //   0.0 dB
constexpr int16_t kVolumeStepQ8 = 256 / 2;                         //   0.5 dB

constexpr uint16_t kTerminalUsbStreaming = 0x0101;
constexpr uint16_t kTerminalMicrophone = 0x0201;
constexpr uint16_t kTerminalSpeaker = 0x0301;

constexpr uint8_t kEpAttrIsoData = 0x09;  // Isochronous + Adaptive/Data
constexpr uint8_t kEpAttrIsoAsync = 0x0D; // Isochronous + Sync/Async

void AppendU16Le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

std::vector<uint8_t> BuildUtf16StringDescriptor(const std::string& asciiOrUtf8) {
    // Encode basic UTF-8 / ASCII characters cleanly into UTF-16LE USB string descriptor
    std::vector<uint8_t> out;
    out.push_back(0); // placeholder for bLength
    out.push_back(kDescString);

    size_t i = 0;
    while (i < asciiOrUtf8.size() && out.size() + 2 <= 254) {
        uint8_t ch = static_cast<uint8_t>(asciiOrUtf8[i]);
        uint16_t cp = ch;
        if ((ch & 0x80u) == 0) {
            ++i;
        } else if ((ch & 0xE0u) == 0xC0u && i + 1 < asciiOrUtf8.size()) {
            cp = static_cast<uint16_t>(((ch & 0x1Fu) << 6) | (static_cast<uint8_t>(asciiOrUtf8[i + 1]) & 0x3Fu));
            i += 2;
        } else if ((ch & 0xF0u) == 0xE0u && i + 2 < asciiOrUtf8.size()) {
            cp = static_cast<uint16_t>(
                ((ch & 0x0Fu) << 12) |
                ((static_cast<uint8_t>(asciiOrUtf8[i + 1]) & 0x3Fu) << 6) |
                (static_cast<uint8_t>(asciiOrUtf8[i + 2]) & 0x3Fu));
            i += 3;
        } else {
            cp = '?';
            ++i;
        }
        AppendU16Le(out, cp);
    }
    out[0] = static_cast<uint8_t>(out.size());
    return out;
}

void PushInputTerminal(std::vector<uint8_t>& out, uint8_t id, uint16_t terminalType) {
    out.push_back(12);
    out.push_back(kDescCsInterface);
    out.push_back(0x02); // INPUT_TERMINAL
    out.push_back(id);
    AppendU16Le(out, terminalType);
    out.push_back(0x00); // bAssocTerminal
    out.push_back(kChannels);
    out.push_back(0x03); // wChannelConfig = FL | FR
    out.push_back(0x00);
    out.push_back(0x00); // iChannelNames
    out.push_back(0x00); // iTerminal
}

void PushFeatureUnit(std::vector<uint8_t>& out, uint8_t unitId, uint8_t sourceId) {
    out.push_back(10);
    out.push_back(kDescCsInterface);
    out.push_back(0x06); // FEATURE_UNIT
    out.push_back(unitId);
    out.push_back(sourceId);
    out.push_back(0x01); // bControlSize = 1 byte
    out.push_back(0x03); // Master channel: MUTE (bit 0) | VOLUME (bit 1)
    out.push_back(0x00); // Channel 1
    out.push_back(0x00); // Channel 2
    out.push_back(0x00); // iFeature
}

void PushOutputTerminal(std::vector<uint8_t>& out, uint8_t id, uint16_t terminalType, uint8_t sourceId) {
    out.push_back(9);
    out.push_back(kDescCsInterface);
    out.push_back(0x03); // OUTPUT_TERMINAL
    out.push_back(id);
    AppendU16Le(out, terminalType);
    out.push_back(0x00); // bAssocTerminal
    out.push_back(sourceId);
    out.push_back(0x00); // iTerminal
}

void PushAudioStreamingGroup(
    std::vector<uint8_t>& out,
    uint8_t ifaceNum,
    uint8_t terminalLink,
    uint8_t endpointAddr,
    uint8_t epAttr) {
    // Alt 0 (zero bandwidth) + Alt 1 (active streaming)
    for (uint8_t alt = 0; alt <= 1; ++alt) {
        out.push_back(9);
        out.push_back(kDescInterface);
        out.push_back(ifaceNum);
        out.push_back(alt);
        out.push_back(alt == 0 ? 0 : 1);
        out.push_back(0x01); // AUDIO
        out.push_back(0x02); // AUDIOSTREAMING
        out.push_back(0x00);
        out.push_back(0x00);
    }

    // Class-Specific AS General (7 bytes)
    out.push_back(7);
    out.push_back(kDescCsInterface);
    out.push_back(0x01); // AS_GENERAL
    out.push_back(terminalLink);
    out.push_back(0x01); // bDelay = 1 ms
    out.push_back(0x01); // wFormatTag = PCM (0x0001)
    out.push_back(0x00);

    // Format Type I (11 bytes): Stereo 16-bit 48000 Hz
    out.push_back(11);
    out.push_back(kDescCsInterface);
    out.push_back(0x02); // FORMAT_TYPE
    out.push_back(0x01); // FORMAT_TYPE_I
    out.push_back(kChannels);
    out.push_back(kBytesPerSample);
    out.push_back(kBitsPerSample);
    out.push_back(0x01); // bSamFreqType = 1 discrete rate
    out.push_back(static_cast<uint8_t>(kSampleRate & 0xFFu));
    out.push_back(static_cast<uint8_t>((kSampleRate >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((kSampleRate >> 16) & 0xFFu));

    // Standard Isochronous Audio Endpoint (9 bytes)
    out.push_back(9);
    out.push_back(kDescEndpoint);
    out.push_back(endpointAddr);
    out.push_back(epAttr);
    AppendU16Le(out, kPacketSizeBytes);
    out.push_back(1);    // bInterval = 1 ms
    out.push_back(0);    // bRefresh
    out.push_back(0);    // bSynchAddress

    // Class-Specific Audio Data Endpoint (7 bytes)
    out.push_back(7);
    out.push_back(kDescCsEndpoint);
    out.push_back(0x01); // EP_GENERAL
    out.push_back(0x00); // bmAttributes
    out.push_back(0x00); // bLockDelayUnits
    out.push_back(0x00);
    out.push_back(0x00);
}

} // namespace

SetupPacket SetupPacket::Parse(const uint8_t raw[8]) noexcept {
    SetupPacket p{};
    p.bmRequestType = raw[0];
    p.bRequest = raw[1];
    p.wValue = static_cast<uint16_t>(raw[2]) | (static_cast<uint16_t>(raw[3]) << 8);
    p.wIndex = static_cast<uint16_t>(raw[4]) | (static_cast<uint16_t>(raw[5]) << 8);
    p.wLength = static_cast<uint16_t>(raw[6]) | (static_cast<uint16_t>(raw[7]) << 8);
    return p;
}

Uac1Descriptors::Uac1Descriptors(
    std::string manufacturer,
    std::string product,
    std::string serial) {
    // 18-byte USB 1.1 Device Descriptor
    device_.reserve(18);
    device_.push_back(18);
    device_.push_back(kDescDevice);
    AppendU16Le(device_, kBcdUsb);
    device_.push_back(0x00); // Interface-defined audio class
    device_.push_back(0x00);
    device_.push_back(0x00);
    device_.push_back(kEp0MaxPacketSize);
    AppendU16Le(device_, kVendorId);
    AppendU16Le(device_, kProductId);
    AppendU16Le(device_, kBcdDevice);
    device_.push_back(1); // iManufacturer
    device_.push_back(2); // iProduct
    device_.push_back(3); // iSerialNumber
    device_.push_back(1); // bNumConfigurations

    // Configuration Descriptor (total 194 bytes)
    config_.reserve(194);
    config_.push_back(9);
    config_.push_back(kDescConfiguration);
    config_.push_back(0x00); // wTotalLength placeholder
    config_.push_back(0x00);
    config_.push_back(kNumInterfaces);
    config_.push_back(kConfigurationValue);
    config_.push_back(0x00); // iConfiguration
    config_.push_back(0x80); // bmAttributes (Bus powered)
    config_.push_back(50);   // bMaxPower (100 mA)

    // Interface 0: Standard AudioControl
    config_.push_back(9);
    config_.push_back(kDescInterface);
    config_.push_back(kInterfaceAudioControl);
    config_.push_back(0);    // bAlternateSetting
    config_.push_back(0);    // bNumEndpoints
    config_.push_back(0x01); // AUDIO
    config_.push_back(0x01); // AUDIOCONTROL
    config_.push_back(0x00);
    config_.push_back(0x00);

    // CS AudioControl Header (10 bytes; wTotalLength = 10 + 2 * (12 + 10 + 9) = 72)
    config_.push_back(10);
    config_.push_back(kDescCsInterface);
    config_.push_back(0x01); // HEADER
    config_.push_back(0x00);
    config_.push_back(0x01); // bcdADC = 1.00
    AppendU16Le(config_, 72);
    config_.push_back(0x02); // bInCollection
    config_.push_back(kInterfaceStreamingPlayback);
    config_.push_back(kInterfaceStreamingCapture);

    // Playback Path: ID 1 -> 2 -> 3
    PushInputTerminal(config_, kEntityPlaybackInputTerminal, kTerminalUsbStreaming);
    PushFeatureUnit(config_, kEntityPlaybackFeatureUnit, kEntityPlaybackInputTerminal);
    PushOutputTerminal(config_, kEntityPlaybackOutputTerminal, kTerminalSpeaker, kEntityPlaybackFeatureUnit);

    // Capture Path: ID 4 -> 5 -> 6
    PushInputTerminal(config_, kEntityCaptureInputTerminal, kTerminalMicrophone);
    PushFeatureUnit(config_, kEntityCaptureFeatureUnit, kEntityCaptureInputTerminal);
    PushOutputTerminal(config_, kEntityCaptureOutputTerminal, kTerminalUsbStreaming, kEntityCaptureFeatureUnit);

    // AudioStreaming Interfaces 1 (Playback OUT) and 2 (Capture IN)
    PushAudioStreamingGroup(
        config_,
        kInterfaceStreamingPlayback,
        kEntityPlaybackInputTerminal,
        kEpPlaybackOut,
        kEpAttrIsoData);
    PushAudioStreamingGroup(
        config_,
        kInterfaceStreamingCapture,
        kEntityCaptureOutputTerminal,
        kEpCaptureIn,
        kEpAttrIsoAsync);

    const uint16_t totalLen = static_cast<uint16_t>(config_.size());
    config_[2] = static_cast<uint8_t>(totalLen & 0xFFu);
    config_[3] = static_cast<uint8_t>((totalLen >> 8) & 0xFFu);

    strings_[0] = {4, kDescString, 0x09, 0x04}; // en-US
    strings_[1] = BuildUtf16StringDescriptor(manufacturer);
    strings_[2] = BuildUtf16StringDescriptor(product);
    strings_[3] = BuildUtf16StringDescriptor(serial);
}

const std::vector<uint8_t>* Uac1Descriptors::FindDescriptor(uint8_t type, uint8_t index) const noexcept {
    if (type == kDescDevice && index == 0) {
        return &device_;
    }
    if (type == kDescConfiguration && index == 0) {
        return &config_;
    }
    if (type == kDescString && index < strings_.size()) {
        return &strings_[index];
    }
    (void)kDescDeviceQualifier;
    return nullptr;
}

Uac1Device::Uac1Device() {
    playbackResampler_.Configure(kSampleRate, 48000, 4096);
    captureResampler_.Configure(48000, kSampleRate, 4096);
    playbackFloatIn_.resize(4096 * kChannels, 0.0f);
    playbackFloatOut_.resize(8192 * kChannels, 0.0f);
    captureFloatIn_.resize(8192 * kChannels, 0.0f);
    captureFloatOut_.resize(4096 * kChannels, 0.0f);
}

void Uac1Device::BindMixer(MixerCore* mixer) noexcept {
    std::lock_guard<std::mutex> lock(stateMutex_);
    mixer_ = mixer;
}

void Uac1Device::ConfigureSampleRate(uint32_t mixerSampleRate) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (mixerSampleRate == 0) mixerSampleRate = 48000;
    mixerSampleRate_ = mixerSampleRate;
    playbackResampler_.Configure(kSampleRate, mixerSampleRate_, 4096);
    captureResampler_.Configure(mixerSampleRate_, kSampleRate, 4096);
}

void Uac1Device::ResetSessionState() noexcept {
    std::lock_guard<std::mutex> lock(stateMutex_);
    configuration_ = 0;
    altSetting_ = {0, 0, 0};
    playbackGainLinear_ = Q8VolumeToLinear(playbackVolumeQ8_, playbackMute_);
    captureGainLinear_ = Q8VolumeToLinear(captureVolumeQ8_, captureMute_);
    playbackRemainderBytes_ = 0;
    captureCarryBytes_ = 0;
    playbackResampler_.Reset();
    captureResampler_.Reset();
}

bool Uac1Device::IsConfigured() const noexcept {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return configuration_ == kConfigurationValue;
}

bool Uac1Device::IsPlaybackActive() const noexcept {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return configuration_ == kConfigurationValue && altSetting_[kInterfaceStreamingPlayback] == 1;
}

bool Uac1Device::IsCaptureActive() const noexcept {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return configuration_ == kConfigurationValue && altSetting_[kInterfaceStreamingCapture] == 1;
}

Uac1Device::ControlResult Uac1Device::HandleControl(
    const SetupPacket& setup,
    const uint8_t* outData,
    size_t outLen) {
    std::lock_guard<std::mutex> lock(stateMutex_);

    if (setup.IsStandard()) {
        return HandleStandard(setup);
    }

    const uint8_t recipient = setup.Recipient();
    const uint8_t selector = setup.ValueHigh();

    if (recipient == kRecipientEndpoint &&
        selector == kSelectorSamplingFreq &&
        (setup.wIndex == kEpPlaybackOut || setup.wIndex == kEpCaptureIn)) {
        return HandleSamplingRate(setup, outData, outLen);
    }

    if (recipient == kRecipientInterface &&
        setup.IndexLow() == kInterfaceAudioControl &&
        (setup.IndexHigh() == kEntityPlaybackFeatureUnit ||
         setup.IndexHigh() == kEntityCaptureFeatureUnit)) {
        return HandleFeatureUnit(setup, outData, outLen);
    }

    return {{}, kUsbipStatusStall};
}

Uac1Device::ControlResult Uac1Device::HandleStandard(const SetupPacket& setup) {
    switch (setup.bRequest) {
    case kReqGetDescriptor: {
        const auto* desc = descriptors_.FindDescriptor(setup.ValueHigh(), setup.ValueLow());
        if (!desc) {
            return {{}, kUsbipStatusStall};
        }
        const size_t n = std::min<size_t>(setup.wLength, desc->size());
        return {std::vector<uint8_t>(desc->begin(), desc->begin() + static_cast<ptrdiff_t>(n)), kUsbipStatusOk};
    }
    case kReqSetAddress:
        return {{}, kUsbipStatusOk};

    case kReqSetConfiguration: {
        if (setup.wValue > 1) {
            return {{}, kUsbipStatusStall};
        }
        configuration_ = setup.ValueLow();
        altSetting_ = {0, 0, 0};
        playbackRemainderBytes_ = 0;
        captureCarryBytes_ = 0;
        playbackResampler_.Reset();
        captureResampler_.Reset();
        return {{}, kUsbipStatusOk};
    }
    case kReqGetConfiguration: {
        const size_t n = std::min<size_t>(setup.wLength, 1);
        std::vector<uint8_t> d(n, configuration_);
        return {std::move(d), kUsbipStatusOk};
    }
    case kReqSetInterface: {
        const uint8_t iface = setup.IndexLow();
        const uint8_t alt = setup.ValueLow();
        if (configuration_ != kConfigurationValue ||
            setup.wValue > 1 ||
            iface > kInterfaceStreamingCapture ||
            (iface == kInterfaceAudioControl && alt != 0)) {
            return {{}, kUsbipStatusStall};
        }
        altSetting_[iface] = alt;
        if (alt == 0) {
            if (iface == kInterfaceStreamingPlayback) {
                playbackRemainderBytes_ = 0;
                playbackResampler_.Reset();
            } else if (iface == kInterfaceStreamingCapture) {
                captureCarryBytes_ = 0;
                captureResampler_.Reset();
            }
        }
        return {{}, kUsbipStatusOk};
    }
    case kReqGetInterface: {
        const uint8_t iface = setup.IndexLow();
        if (iface >= altSetting_.size()) {
            return {{}, kUsbipStatusStall};
        }
        const size_t n = std::min<size_t>(setup.wLength, 1);
        std::vector<uint8_t> d(n, altSetting_[iface]);
        return {std::move(d), kUsbipStatusOk};
    }
    case kReqGetStatus:
    case kReqSynchFrame: {
        const size_t n = std::min<size_t>(setup.wLength, 2);
        return {std::vector<uint8_t>(n, 0), kUsbipStatusOk};
    }
    case kReqClearFeature:
    case kReqSetFeature:
        return {{}, kUsbipStatusOk};

    default:
        return {{}, kUsbipStatusStall};
    }
}

Uac1Device::ControlResult Uac1Device::HandleSamplingRate(
    const SetupPacket& setup,
    const uint8_t* outData,
    size_t outLen) {
    auto rateVec = [&](size_t maxLen) {
        std::vector<uint8_t> r{
            static_cast<uint8_t>(kSampleRate & 0xFFu),
            static_cast<uint8_t>((kSampleRate >> 8) & 0xFFu),
            static_cast<uint8_t>((kSampleRate >> 16) & 0xFFu)
        };
        if (r.size() > maxLen) r.resize(maxLen);
        return r;
    };

    switch (setup.bRequest) {
    case kAudioSetCur: {
        if (!outData || outLen < 3) {
            return {{}, kUsbipStatusStall};
        }
        const uint32_t rate = static_cast<uint32_t>(outData[0]) |
                              (static_cast<uint32_t>(outData[1]) << 8) |
                              (static_cast<uint32_t>(outData[2]) << 16);
        if (rate != kSampleRate) {
            return {{}, kUsbipStatusStall};
        }
        return {{}, kUsbipStatusOk};
    }
    case kAudioGetCur:
    case kAudioGetMin:
    case kAudioGetMax:
        return {rateVec(setup.wLength), kUsbipStatusOk};
    case kAudioGetRes: {
        std::vector<uint8_t> r{1, 0, 0};
        if (r.size() > setup.wLength) r.resize(setup.wLength);
        return {std::move(r), kUsbipStatusOk};
    }
    default:
        return {{}, kUsbipStatusStall};
    }
}

Uac1Device::ControlResult Uac1Device::HandleFeatureUnit(
    const SetupPacket& setup,
    const uint8_t* outData,
    size_t outLen) {
    const bool isPlayback = (setup.IndexHigh() == kEntityPlaybackFeatureUnit);
    bool& mute = isPlayback ? playbackMute_ : captureMute_;
    int16_t& vol = isPlayback ? playbackVolumeQ8_ : captureVolumeQ8_;
    float& cachedGain = isPlayback ? playbackGainLinear_ : captureGainLinear_;

    switch (setup.ValueHigh()) {
    case kSelectorMute:
        if (setup.bRequest == kAudioSetCur) {
            if (outData && outLen >= 1) {
                mute = (outData[0] != 0);
                cachedGain = Q8VolumeToLinear(vol, mute);
            }
            return {{}, kUsbipStatusOk};
        }
        if (setup.bRequest == kAudioGetCur) {
            const size_t n = std::min<size_t>(setup.wLength, 1);
            return {std::vector<uint8_t>(n, mute ? 1 : 0), kUsbipStatusOk};
        }
        return {{}, kUsbipStatusStall};

    case kSelectorVolume: {
        auto i16Vec = [&](int16_t v) {
            std::vector<uint8_t> r{
                static_cast<uint8_t>(static_cast<uint16_t>(v) & 0xFFu),
                static_cast<uint8_t>((static_cast<uint16_t>(v) >> 8) & 0xFFu)
            };
            if (r.size() > setup.wLength) r.resize(setup.wLength);
            return r;
        };
        switch (setup.bRequest) {
        case kAudioSetCur:
            if (outData && outLen >= 2) {
                vol = static_cast<int16_t>(
                    static_cast<uint16_t>(outData[0]) | (static_cast<uint16_t>(outData[1]) << 8));
                cachedGain = Q8VolumeToLinear(vol, mute);
            }
            return {{}, kUsbipStatusOk};
        case kAudioGetCur: return {i16Vec(vol), kUsbipStatusOk};
        case kAudioGetMin: return {i16Vec(kVolumeMinQ8), kUsbipStatusOk};
        case kAudioGetMax: return {i16Vec(kVolumeMaxQ8), kUsbipStatusOk};
        case kAudioGetRes: return {i16Vec(kVolumeStepQ8), kUsbipStatusOk};
        default: return {{}, kUsbipStatusStall};
        }
    }
    default:
        return {{}, kUsbipStatusStall};
    }
}

float Uac1Device::Q8VolumeToLinear(int16_t q8, bool muted) noexcept {
    if (muted || q8 <= kVolumeMinQ8) {
        return 0.0f;
    }
    const float db = static_cast<float>(q8) / 256.0f;
    return std::pow(10.0f, std::clamp(db, -60.0f, 12.0f) / 20.0f);
}

size_t Uac1Device::WritePlaybackPcm(const uint8_t* pcmBytes, size_t byteCount) {
    if (!pcmBytes || byteCount == 0) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(stateMutex_);
    if (configuration_ != kConfigurationValue || altSetting_[kInterfaceStreamingPlayback] != 1) {
        return byteCount;
    }
    if (!mixer_) {
        return byteCount;
    }

    const float endpointGain = playbackGainLinear_;
    constexpr float kScale = 1.0f / 32768.0f;
    size_t offset = 0;
    size_t totalFramesIn = 0;

    // Complete any split 4-byte frame from previous URB
    if (playbackRemainderBytes_ > 0) {
        const size_t needed = kFrameBytes - playbackRemainderBytes_;
        const size_t copyLen = std::min(needed, byteCount);
        std::memcpy(playbackRemainder_.data() + playbackRemainderBytes_, pcmBytes, copyLen);
        playbackRemainderBytes_ += copyLen;
        offset += copyLen;
        if (playbackRemainderBytes_ == kFrameBytes) {
            const auto* s16 = reinterpret_cast<const int16_t*>(playbackRemainder_.data());
            playbackFloatIn_[0] = static_cast<float>(s16[0]) * kScale * endpointGain;
            playbackFloatIn_[1] = static_cast<float>(s16[1]) * kScale * endpointGain;
            totalFramesIn = 1;
            playbackRemainderBytes_ = 0;
        }
    }

    const size_t remainingBytes = byteCount - offset;
    const size_t alignedFrames = remainingBytes / kFrameBytes;
    const size_t maxProcessFrames = playbackFloatIn_.size() / kChannels;
    const size_t framesToDecode = std::min(alignedFrames, maxProcessFrames - totalFramesIn);

    const uint8_t* srcPtr = pcmBytes + offset;
    if (framesToDecode > 0) {
        float* dstFloat = playbackFloatIn_.data() + totalFramesIn * kChannels;
        if (endpointGain == 0.0f) {
            std::memset(dstFloat, 0, framesToDecode * kChannels * sizeof(float));
        } else if ((reinterpret_cast<uintptr_t>(srcPtr) & 1u) == 0u) {
            dsp::DecodeInt16ToFloat(
                reinterpret_cast<const int16_t*>(srcPtr),
                dstFloat,
                framesToDecode * kChannels,
                endpointGain);
        } else {
            for (size_t f = 0; f < framesToDecode; ++f) {
                const uint8_t* p = srcPtr + f * kFrameBytes;
                const int16_t l = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
                const int16_t r = static_cast<int16_t>(static_cast<uint16_t>(p[2]) | (static_cast<uint16_t>(p[3]) << 8));
                dstFloat[f * 2 + 0] = static_cast<float>(l) * kScale * endpointGain;
                dstFloat[f * 2 + 1] = static_cast<float>(r) * kScale * endpointGain;
            }
        }
    }
    totalFramesIn += framesToDecode;

    const size_t leftover = remainingBytes - alignedFrames * kFrameBytes;
    if (leftover > 0) {
        std::memcpy(playbackRemainder_.data(), pcmBytes + byteCount - leftover, leftover);
        playbackRemainderBytes_ = leftover;
    }

    if (totalFramesIn > 0) {
        const double target = static_cast<double>(mixer_->TargetRingBufferFillFrames());
        const double avail = static_cast<double>(mixer_->InputAvailableFrames(kVirtualInputIndex));
        const double fillErr = (target > 1.0) ? ((avail - target) / target) : 0.0;
        playbackResampler_.UpdateDriftControl(fillErr);

        const size_t maxOut = playbackFloatOut_.size() / kChannels;
        const size_t safeFrames = std::min(totalFramesIn, maxOut);
        if (endpointGain == 0.0f &&
            playbackResampler_.IsBypass() &&
            playbackResampler_.IsHistorySilent()) {
            playbackResampler_.AdvanceSilent(safeFrames);
            std::memset(playbackFloatOut_.data(), 0, safeFrames * kChannels * sizeof(float));
            mixer_->PushInputFrames(kVirtualInputIndex, playbackFloatOut_.data(), safeFrames);
        } else {
            const size_t resampledFrames = playbackResampler_.ProcessStereo(
                playbackFloatIn_.data(),
                totalFramesIn,
                playbackFloatOut_.data(),
                maxOut);

            if (resampledFrames > 0) {
                mixer_->PushInputFrames(kVirtualInputIndex, playbackFloatOut_.data(), resampledFrames);
            }
        }
    }

    return byteCount;
}

void Uac1Device::ReadCapturePcm(uint8_t* outBytes, size_t byteCount) {
    if (!outBytes || byteCount == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(stateMutex_);
    if (configuration_ != kConfigurationValue ||
        altSetting_[kInterfaceStreamingCapture] != 1 ||
        !mixer_) {
        std::memset(outBytes, 0, byteCount);
        return;
    }

    const float endpointGain = captureGainLinear_;
    size_t written = 0;

    // Drain any partial carry bytes from a previous non-4-byte-aligned request
    while (captureCarryBytes_ > 0 && written < byteCount) {
        outBytes[written++] = captureFrame_[kFrameBytes - captureCarryBytes_];
        --captureCarryBytes_;
    }

    const size_t remaining = byteCount - written;
    const size_t neededOutFrames = remaining / kFrameBytes;
    const size_t tailBytes = remaining % kFrameBytes;
    const size_t totalEncodeFrames = neededOutFrames + (tailBytes > 0 ? 1 : 0);

    if (totalEncodeFrames == 0) {
        return;
    }

    const size_t clampedOutFrames = std::min(totalEncodeFrames, captureFloatOut_.size() / kChannels);
    const double target = static_cast<double>(mixer_->TargetRingBufferFillFrames());
    const double avail = static_cast<double>(mixer_->OutputAvailableFrames(kVirtualOutputIndex));
    const double fillErr = (target > 1.0) ? ((avail - target) / target) : 0.0;
    captureResampler_.UpdateDriftControl(fillErr);

    const size_t wantInFrames = std::clamp<size_t>(
        captureResampler_.RequiredInputFrames(clampedOutFrames),
        1,
        captureFloatIn_.size() / kChannels);

    mixer_->PopOutputFrames(kVirtualOutputIndex, captureFloatIn_.data(), wantInFrames);

    // Silence/Mute fast-path: skip resampling and float->int16 PCM encoding completely
    if (endpointGain == 0.0f ||
        (captureResampler_.IsBypass() &&
         captureResampler_.IsHistorySilent() &&
         dsp::IsBufferSilent(captureFloatIn_.data(), wantInFrames * kChannels))) {
        if (endpointGain == 0.0f) {
            captureResampler_.AdvanceSilent(wantInFrames);
        }
        std::memset(outBytes + written, 0, remaining);
        captureCarryBytes_ = 0;
        return;
    }

    const size_t produced = captureResampler_.ProcessStereo(
        captureFloatIn_.data(),
        wantInFrames,
        captureFloatOut_.data(),
        clampedOutFrames);
    if (produced < clampedOutFrames) {
        std::memset(
            captureFloatOut_.data() + produced * kChannels,
            0,
            (clampedOutFrames - produced) * kChannels * sizeof(float));
    }

    const size_t bulkFrames = std::min(neededOutFrames, clampedOutFrames);
    if (bulkFrames > 0) {
        uint8_t* bulkDst = outBytes + written;
        if ((reinterpret_cast<uintptr_t>(bulkDst) & 1u) == 0u) {
            dsp::EncodeFloatToInt16(
                captureFloatOut_.data(),
                reinterpret_cast<int16_t*>(bulkDst),
                bulkFrames * kChannels,
                endpointGain);
        } else {
            for (size_t f = 0; f < bulkFrames; ++f) {
                const float l = std::clamp(captureFloatOut_[f * 2 + 0] * endpointGain, -1.0f, 1.0f);
                const float r = std::clamp(captureFloatOut_[f * 2 + 1] * endpointGain, -1.0f, 1.0f);
                const int16_t sL = static_cast<int16_t>(std::lrintf(l * 32767.0f));
                const int16_t sR = static_cast<int16_t>(std::lrintf(r * 32767.0f));
                bulkDst[f * 4 + 0] = static_cast<uint8_t>(static_cast<uint16_t>(sL) & 0xFFu);
                bulkDst[f * 4 + 1] = static_cast<uint8_t>((static_cast<uint16_t>(sL) >> 8) & 0xFFu);
                bulkDst[f * 4 + 2] = static_cast<uint8_t>(static_cast<uint16_t>(sR) & 0xFFu);
                bulkDst[f * 4 + 3] = static_cast<uint8_t>((static_cast<uint16_t>(sR) >> 8) & 0xFFu);
            }
        }
        if (bulkFrames < neededOutFrames) {
            const size_t zeroStart = bulkFrames * kFrameBytes;
            std::memset(bulkDst + zeroStart, 0, remaining - zeroStart);
        }
    }

    if (tailBytes > 0 && neededOutFrames < clampedOutFrames) {
        const float l = std::clamp(captureFloatOut_[neededOutFrames * 2 + 0] * endpointGain, -1.0f, 1.0f);
        const float r = std::clamp(captureFloatOut_[neededOutFrames * 2 + 1] * endpointGain, -1.0f, 1.0f);
        const int16_t sL = static_cast<int16_t>(std::lrintf(l * 32767.0f));
        const int16_t sR = static_cast<int16_t>(std::lrintf(r * 32767.0f));
        captureFrame_[0] = static_cast<uint8_t>(static_cast<uint16_t>(sL) & 0xFFu);
        captureFrame_[1] = static_cast<uint8_t>((static_cast<uint16_t>(sL) >> 8) & 0xFFu);
        captureFrame_[2] = static_cast<uint8_t>(static_cast<uint16_t>(sR) & 0xFFu);
        captureFrame_[3] = static_cast<uint8_t>((static_cast<uint16_t>(sR) >> 8) & 0xFFu);
        std::memcpy(outBytes + byteCount - tailBytes, captureFrame_.data(), tailBytes);
        captureCarryBytes_ = kFrameBytes - tailBytes;
    }
}

} // namespace scammixer::uac1
